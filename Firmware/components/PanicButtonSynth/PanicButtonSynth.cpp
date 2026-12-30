////////////////////////////////////////////////////////////////////////////////
//
// PanicButtonSynth.cpp
//
////////////////////////////////////////////////////////////////////////////////

#include "PanicButtonSynth.h"
#include <math.h>
#include <algorithm>
#include "RaftUtils.h"
#include "RaftJson.h"
#include "DeviceTypeRecordDynamic.h"
#include "driver/gpio.h"
#include <dirent.h>
#include <sys/stat.h>

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Constructor
PanicButtonSynth::PanicButtonSynth(const char* pDeviceClassName, const char* pConfigStr)
    : RaftDevice(pDeviceClassName, pConfigStr)
{
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Destructor
PanicButtonSynth::~PanicButtonSynth()
{
    if (_synthReady)
        _synth.end();
    setAmp(false);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Setup: read config, start the amp control pin and the synth engine
void PanicButtonSynth::setup()
{
    RaftDevice::setup();

    // Config (defaults are the PanicButton's pins - see the plan for the netlist)
    _bckPin = deviceConfig.getInt("bckPin", 0);
    _wsPin = deviceConfig.getInt("wsPin", 10);
    _dataPin = deviceConfig.getInt("dataPin", 3);
    _ampEnPin = deviceConfig.getInt("ampEnPin", 9);
    _i2sPort = deviceConfig.getInt("i2sPort", 1);
    _renderCore = deviceConfig.getInt("renderCore", 0);
    int renderPriority = deviceConfig.getInt("renderPriority", 18);
    // The task that reads clips from the file systems into a 128 ms ring buffer: above the mic task (priority 5 on
    // core 0) or long files break up while it is busy; it waits on the card or sleeps nearly all the time
    int streamCore = std::clamp<int>(deviceConfig.getInt("streamCore", 0), 0, 1);
    int streamPriority = std::clamp<int>(deviceConfig.getInt("streamPriority", 7), 1, (int)configMAX_PRIORITIES - 2);
    // Output buffering: outBufs DMA buffers of outBufFrames samples are queued ahead of the speaker, so a new note is
    // heard after up to outBufs * outBufFrames / sampleRate (4 x 256 at 32 kHz = 32 ms). Fewer or smaller buffers
    // lower that latency but leave less margin for the render task (see loadPct)
    int outBufs = std::clamp<int>(deviceConfig.getInt("outBufs", 4), 2, 16);
    int outBufFrames = std::clamp<int>(deviceConfig.getInt("outBufFrames", 256), 64, 511);
    _sampleRate = deviceConfig.getLong("sampleRate", 32000);
    _numVoices = std::clamp<uint32_t>((uint32_t)deviceConfig.getLong("voices", 8), (uint32_t)1, MAX_NUM_VOICES);
    _maxVolume = std::clamp<uint32_t>((uint32_t)deviceConfig.getLong("maxVolume", 160), (uint32_t)0, (uint32_t)255);
    _volumePct = std::clamp<int>((int)deviceConfig.getLong("volume", 60), 0, 100);
    _saveVolume = deviceConfig.getBool("saveVolume", false);
    if (_saveVolume)
        _volumePct = std::clamp<int>((int)_savedSettings.getLong("volume", _volumePct), 0, 100);
    _pubMs = std::clamp<uint32_t>((uint32_t)deviceConfig.getLong("pubMs", 50), (uint32_t)10, (uint32_t)10000);
    _ampIdleOffMs = deviceConfig.getLong("ampIdleOffMs", 3000);

    _voiceNote.assign(_numVoices, 0);
    _voiceStartMs.assign(_numVoices, 0);

    // Clips: the last voice is reserved for them when the clip folder is configured (empty string: no clips).
    // clipDir is a comma-separated list of folders searched in order (e.g. "/sd/clips,/local/clips")
    _clipDir = deviceConfig.getString("clipDir", _clipDir.c_str());
    _clipDirs.clear();
    int from = 0;
    while (from <= (int)_clipDir.length())
    {
        int comma = _clipDir.indexOf(',', from);
        if (comma < 0) comma = _clipDir.length();
        String dir = _clipDir.substring(from, comma);
        dir.trim();
        if (dir.length())
            _clipDirs.push_back(dir);
        from = comma + 1;
    }
    _clipVoice = (_clipDirs.size() > 0) && (_numVoices >= 2) ? (int)_numVoices - 1 : -1;
    if (_clipVoice >= 0)
        scanClips();

    // Amp shutdown control (SD_MODE: low = shutdown, high = on, left channel)
    if (_ampEnPin >= 0)
    {
        gpio_reset_pin((gpio_num_t)_ampEnPin);
        gpio_set_direction((gpio_num_t)_ampEnPin, GPIO_MODE_OUTPUT);
        gpio_set_level((gpio_num_t)_ampEnPin, 0);
    }

    // Engine
    _synth.setSampleRate(_sampleRate);
    _synth.setOutputOptions(_i2sPort, _renderCore, renderPriority);
    _synth.setStreamTaskOptions(streamCore, streamPriority);
    _synth.setOutputBuffering(outBufs, outBufFrames);
    if (!_synth.begin(_bckPin, _wsPin, _dataPin))
    {
        LOG_E(MODULE_PREFIX, "setup synth begin FAILED bck %d ws %d data %d i2sPort %d", _bckPin, _wsPin, _dataPin, _i2sPort);
        return;
    }
    applyMasterVolume();
    for (uint32_t v = 0; v < _numVoices; v++)
        applyInstrument(v);
    _synthReady = true;

    // Initial status
    formStatus(_status);
    _statusChangeMs = millis();

    LOG_I(MODULE_PREFIX, "setup OK %s bck %d ws %d data %d ampEn %d i2sPort %d rate %d voices %d maxVol %d core %d prio %d "
                "outBuf %dx%d (%dms)",
                getDeviceID().toString().c_str(), _bckPin, _wsPin, _dataPin, _ampEnPin, _i2sPort, (int)_sampleRate,
                (int)_numVoices, (int)_maxVolume, _renderCore, renderPriority,
                outBufs, outBufFrames, _sampleRate ? (int)((uint64_t)outBufs * outBufFrames * 1000 / _sampleRate) : 0);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Loop: amp idle shutdown, and status for publishing
void PanicButtonSynth::loop()
{
    if (!_synthReady)
        return;
    uint32_t nowMs = millis();
    if (!Raft::isTimeout(nowMs, _lastStatusCheckMs, _pubMs))
        return;
    _lastStatusCheckMs = nowMs;

    // A clip that has reached its end releases its voice and closes its file
    if (_clipPlaying && !_synth.isStreamPlaying(_clipVoice))
        finishClip();

    // A part of a clip fades out before its end point (the stream stops there)
    if (_clipPlaying && _clipEndMs && !_clipFading)
    {
        uint32_t posMs = _synth.getStreamPositionMs(_clipVoice);
        if (posMs + _clipFadeMs >= _clipEndMs)
        {
            _clipFading = true;
            _synth.setEnv(_clipVoice, 1, 0, 255, _clipFadeMs ? _clipFadeMs : 10);
            _synth.noteOff(_clipVoice);
        }
    }

    // Scan again when asked (clips uploaded over Wi-Fi)
    if (_rescanWanted)
    {
        _rescanWanted = false;
        scanClips();
    }

    // A clip folder was not there at setup (the file systems mount after the devices): look again a few times
    if ((_clipVoice >= 0) && (_clipNames.empty() || _clipDirMissing) && (_clipScanRetries < 4) && (nowMs > 2500 + _clipScanRetries * 3000))
    {
        _clipScanRetries++;
        scanClips();
    }

    // Voices that have finished (released to idle) no longer hold a note
    bool anySounding = _clipPlaying;
    for (uint32_t v = 0; v < _numVoices; v++)
    {
        if (isVoiceSounding(v))
            anySounding = true;
        else
            _voiceNote[v] = 0;
    }

    // Amp off after a while with nothing sounding (saves power, no hiss)
    if (anySounding)
        _lastSoundMs = nowMs;
    else if (_ampOn && Raft::isTimeout(nowMs, _lastSoundMs, _ampIdleOffMs))
        setAmp(false);

    // Status changed?
    std::vector<uint8_t> status;
    formStatus(status);
    if (status != _status)
    {
        _status.swap(status);
        _statusChangeMs = nowMs;
    }
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Named values: idleMs (ms since a note last sounded: while one sounds it stays below pubMs, as the time
///        is updated in loop())
double PanicButtonSynth::getNamedValue(const char* pParam, bool& isFresh) const
{
    isFresh = false;
    if (!_synthReady || !pParam)
        return 0;
    isFresh = true;
    if (strcasecmp(pParam, "idleMs") == 0)
        return (double)(millis() - _lastSoundMs);
    if (strcasecmp(pParam, "clip") == 0)
        return _clipPlaying ? _clipNum : 0;
    if (strcasecmp(pParam, "clipMs") == 0)
        return _clipPlaying ? (double)(millis() - _clipStartMs) : 0;
    if (strcasecmp(pParam, "volume") == 0)
        return _volumePct;
    if (strcasecmp(pParam, "volCapPct") == 0)
        return _volCapPct;
    if (strcasecmp(pParam, "underruns") == 0)
        return const_cast<ESP32Synth&>(_synth).getStreamUnderruns();
    isFresh = false;
    return 0;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Set a named value: volCapPct (0-100, a cap on the volume setting)
bool PanicButtonSynth::setNamedValue(const char* pParam, double value)
{
    if (!pParam || (strcasecmp(pParam, "volCapPct") != 0))
        return false;
    _volCapPct = (uint8_t)std::clamp<int>((int)value, 0, 100);
    if (_synthReady)
        applyMasterVolume();
    return true;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Binary command (an action): opcode then values
RaftRetCode PanicButtonSynth::sendCmdBinary(uint32_t formatCode, const uint8_t* pData, uint32_t dataLen)
{
    if (!_synthReady)
        return RAFT_INVALID_OPERATION;
    if (!pData || (dataLen == 0))
        return RAFT_INVALID_DATA;
    uint8_t cmd = pData[0];
    auto needLen = [dataLen](uint32_t len) { return dataLen >= len; };
    switch (cmd)
    {
        case CMD_NOTE_ON:
            if (!needLen(2)) return RAFT_INVALID_DATA;
            startNote(pData[1] & 0x7f);
            break;
        case CMD_NOTE_OFF:
            if (!needLen(2)) return RAFT_INVALID_DATA;
            stopNote(pData[1] & 0x7f);
            break;
        case CMD_ALL_OFF:
            allNotesOff();
            break;
        case CMD_GLIDE:
            if (!needLen(2)) return RAFT_INVALID_DATA;
            glideTo(pData[1] & 0x7f);
            break;
        case CMD_VELOCITY:
            if (!needLen(2)) return RAFT_INVALID_DATA;
            _velocity = std::clamp<int>((int)pData[1], 1, 127);
            break;
        case CMD_GLIDE_MS:
            if (!needLen(3)) return RAFT_INVALID_DATA;
            _glideMs = pData[1] | (pData[2] << 8);
            break;
        case CMD_BEND:
            if (!needLen(3)) return RAFT_INVALID_DATA;
            _bendCents = std::clamp<int>((int)(int16_t)(pData[1] | (pData[2] << 8)), -1200, 1200);
            for (uint32_t v = 0; v < _numVoices; v++)
                if ((_voiceNote[v] != 0) && isVoiceSounding(v))
                    applyBendAndVibrato(v);
#ifdef DEBUG_PANICBUTTON_SYNTH_BEND
            {
                String voicesStr;
                for (uint32_t v = 0; v < _numVoices; v++)
                {
                    if (!_synth.isVoiceActive(v))
                        continue;
                    char buf[80];
                    snprintf(buf, sizeof(buf), " v%d note %d env %d freq %u", (int)v, _voiceNote[v], (int)_synth.getEnvState(v),
                                (unsigned)_synth.getFrequencyCentiHz(v));
                    voicesStr += buf;
                }
                LOG_I(MODULE_PREFIX, "bend %d cents (len %d bytes %02x %02x %02x) voices:%s", _bendCents, (int)dataLen,
                            pData[0], pData[1], pData[2], voicesStr.c_str());
            }
#endif
            break;
        case CMD_VIBRATO:
            if (!needLen(2)) return RAFT_INVALID_DATA;
            _vibratoPct = std::clamp<int>((int)pData[1], 0, 100);
            for (uint32_t v = 0; v < _numVoices; v++)
                if ((_voiceNote[v] != 0) && isVoiceSounding(v))
                    applyBendAndVibrato(v);
            break;
        case CMD_INSTRUMENT:
            if (!needLen(2) || (pData[1] >= INST_COUNT)) return RAFT_INVALID_DATA;
            _instrument = pData[1];
            break;
        case CMD_VOLUME:
        {
            if (!needLen(2)) return RAFT_INVALID_DATA;
            uint8_t pct = std::clamp<int>((int)pData[1], 0, 100);
            if (_saveVolume && (pct != _volumePct))
                _savedSettings.setJsonDoc((R"({"volume":)" + String(pct) + "}").c_str());
            _volumePct = pct;
            applyMasterVolume();
            break;
        }
        case CMD_PLAY_CLIP:
            if (!needLen(2)) return RAFT_INVALID_DATA;
            if (!playClip((uint32_t)pData[1]))
                return RAFT_INVALID_DATA;
            break;
        case CMD_STOP_CLIP:
            stopClip();
            break;
        default:
            return RAFT_INVALID_OPERATION;
    }
    return RAFT_OK;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief JSON command: {"play":"<clip name>"} or {"stopClip":1} (clips by name; the binary action takes a number)
RaftRetCode PanicButtonSynth::sendCmdJSON(const char* jsonCmd)
{
    if (!jsonCmd)
        return RAFT_INVALID_DATA;
    RaftJson cmd(jsonCmd, false);
    String clip = cmd.getString("play", "");
    if (clip.length())
    {
        // A path (e.g. /sd/music/track.wav) plays as it is; otherwise a clip name from the clip folders.
        // Optional start, end and fade in seconds play a part of the file: {"play":"levels","start":43,"end":55.5}
        uint32_t startMs = (uint32_t)(cmd.getDouble("start", 0) * 1000);
        uint32_t endMs = (uint32_t)(cmd.getDouble("end", 0) * 1000);
        uint32_t fadeMs = (uint32_t)(cmd.getDouble("fade", DEFAULT_CLIP_FADE_MS / 1000.0) * 1000);
        return playClip(clip, startMs, endMs, fadeMs) ? RAFT_OK : RAFT_INVALID_DATA;
    }
    if (cmd.getBool("stopClip", false))
    {
        stopClip();
        return RAFT_OK;
    }
    if (cmd.getBool("rescan", false))
    {
        _rescanWanted = true;
        return RAFT_OK;
    }
    return RAFT_INVALID_DATA;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Start a note on a voice (reusing one already playing the note, else a free one, else the oldest)
void PanicButtonSynth::startNote(uint8_t note)
{
    int voice = allocVoice(note);
    setAmp(true);
    applyInstrument(voice);
    _voiceNote[voice] = note;
    _synth.noteOn(voice, voiceCentiHz(note), _velocity * 2);
    applyBendAndVibrato(voice);
    _voiceStartMs[voice] = millis();
    _newestVoice = voice;
    _lastSoundMs = millis();
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Release a note (every voice playing it)
void PanicButtonSynth::stopNote(uint8_t note)
{
    for (uint32_t v = 0; v < _numVoices; v++)
    {
        if (_voiceNote[v] == note)
        {
            _synth.noteOff(v);
            _voiceNote[v] = 0;
        }
    }
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Glide (portamento): slide the newest sounding voice to a note, or start it if nothing is sounding
void PanicButtonSynth::glideTo(uint8_t note)
{
    if ((_newestVoice >= 0) && (_voiceNote[_newestVoice] != 0) && isVoiceSounding(_newestVoice))
    {
        _voiceNote[_newestVoice] = note;
        _synth.slideFreqTo(_newestVoice, voiceCentiHz(note), _glideMs);
        _lastSoundMs = millis();
        return;
    }
    startNote(note);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Release all voices
void PanicButtonSynth::allNotesOff()
{
    for (uint32_t v = 0; v < _numVoices; v++)
    {
        _synth.noteOff(v);
        _voiceNote[v] = 0;
    }
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Choose a voice for a note
int PanicButtonSynth::allocVoice(uint8_t note)
{
    // The clip voice is never used for notes
    uint32_t numNoteVoices = (_clipVoice >= 0) ? (uint32_t)_clipVoice : _numVoices;
    // Already playing this note
    for (uint32_t v = 0; v < numNoteVoices; v++)
        if (_voiceNote[v] == note)
            return v;
    // Free
    for (uint32_t v = 0; v < numNoteVoices; v++)
        if (!isVoiceSounding(v))
            return v;
    // Oldest
    int oldest = 0;
    for (uint32_t v = 1; v < numNoteVoices; v++)
        if ((int32_t)(_voiceStartMs[v] - _voiceStartMs[oldest]) < 0)
            oldest = v;
    return oldest;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Find the clips: *.wav in the clipDir folders (the first folder with a name wins), listed in name order
///        (clip numbers are 1-based positions in that list)
void PanicButtonSynth::scanClips()
{
    std::vector<std::pair<String, String>> found;   // name, path
    _clipDirMissing = false;
    for (const String& dir : _clipDirs)
    {
        DIR* pDir = opendir(dir.c_str());
        if (!pDir)
        {
            _clipDirMissing = true;
            if (_clipScanRetries >= 4)
                LOG_I(MODULE_PREFIX, "scanClips no folder %s", dir.c_str());
            continue;
        }
        struct dirent* pEnt;
        while (((pEnt = readdir(pDir)) != nullptr) && (found.size() < 200))
        {
            String name(pEnt->d_name);
            if ((name.length() < 5) || !name.endsWith(".wav"))
                continue;
            name = name.substring(0, name.length() - 4);
            if (name.length() == 0)
                continue;
            bool dup = false;
            for (auto& f : found)
                if (f.first.equalsIgnoreCase(name)) { dup = true; break; }
            if (!dup)
                found.push_back({name, dir + "/" + name + ".wav"});
        }
        closedir(pDir);
    }
    std::sort(found.begin(), found.end(), [](const std::pair<String, String>& a, const std::pair<String, String>& b) { return strcmp(a.first.c_str(), b.first.c_str()) < 0; });
    _clipNames.clear();
    _clipPaths.clear();
    String list;
    for (auto& f : found)
    {
        _clipNames.push_back(f.first);
        _clipPaths.push_back(f.second);
        list += (list.length() ? "," : "") + f.first;
    }
    if (_clipNames.size() || (_clipScanRetries >= 4))
        LOG_I(MODULE_PREFIX, "scanClips %d in %s: %s", (int)_clipNames.size(), _clipDir.c_str(), list.c_str());
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Clip number (1..N) of a clip by name (case-insensitive), or 0
int PanicButtonSynth::clipNumber(const String& name) const
{
    for (uint32_t i = 0; i < _clipNames.size(); i++)
        if (_clipNames[i].equalsIgnoreCase(name))
            return i + 1;
    return 0;
}

bool PanicButtonSynth::playClip(const String& name)
{
    int num = clipNumber(name);
    if (num == 0)
    {
        LOG_W(MODULE_PREFIX, "playClip no clip %s", name.c_str());
        _clipFails++;
        return false;
    }
    return playClip((uint32_t)num);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Play a clip on the reserved voice (any clip already playing stops). The voice gets a flat envelope and
///        its frequency set to the stream's root so the file plays at its own speed
bool PanicButtonSynth::playClip(uint32_t clipNum)
{
    if ((clipNum == 0) || (clipNum > _clipPaths.size()))
        return false;
    return playClipPath(_clipPaths[clipNum - 1]) && ((_clipNum = clipNum) != 0);
}

/// @brief A clip by name or path, in part when startMs/endMs are given
bool PanicButtonSynth::playClip(const String& nameOrPath, uint32_t startMs, uint32_t endMs, uint32_t fadeMs)
{
    if (nameOrPath.startsWith("/"))
        return playClipPath(nameOrPath, startMs, endMs, fadeMs);
    int num = clipNumber(nameOrPath);
    if (num == 0)
    {
        LOG_W(MODULE_PREFIX, "playClip no clip %s", nameOrPath.c_str());
        _clipFails++;
        return false;
    }
    return playClipPath(_clipPaths[num - 1], startMs, endMs, fadeMs) && ((_clipNum = num) != 0);
}

bool PanicButtonSynth::playClipPath(const String& path, uint32_t startMs, uint32_t endMs, uint32_t fadeMs)
{
    if (!_synthReady || (_clipVoice < 0))
        return false;
    if (_clipPlaying)
        finishClip();
    uint32_t clipNum = 255;
    setAmp(true);
    _synth.setVibrato(_clipVoice, 0, 0);
    _synth.setEnv(_clipVoice, 1, 0, 255, 10);
    _synth.setFrequency(_clipVoice, 26163);
    int8_t stream = (startMs || endMs) ? _synth.playStreamPart(_clipVoice, path.c_str(), startMs, endMs, 255, 26163)
                                       : _synth.playStream(_clipVoice, path.c_str(), 255, 26163, false);
    if (stream < 0)
    {
        LOG_W(MODULE_PREFIX, "playClip %s failed (not a supported WAV, or no stream slot)", path.c_str());
        _clipFails++;
        return false;
    }
    uint32_t durationMs = _synth.getStreamDurationMs(_clipVoice);
    _clipPlaying = true;
    _clipNum = clipNum;
    _clipStartMs = millis();
    _lastSoundMs = _clipStartMs;
    _clipsPlayed++;
    _clipEndMs = (endMs && (endMs < durationMs)) ? endMs : 0;
    _clipFadeMs = _clipEndMs ? fadeMs : 0;
    _clipFading = false;
    if (startMs || endMs)
    {
        LOG_I(MODULE_PREFIX, "playClip %s from %u.%03u to %u.%03u s of %u ms, fade %u ms", path.c_str(),
                (unsigned)(startMs / 1000), (unsigned)(startMs % 1000), (unsigned)(endMs / 1000), (unsigned)(endMs % 1000),
                (unsigned)durationMs, (unsigned)_clipFadeMs);
    }
    else
    {
        LOG_I(MODULE_PREFIX, "playClip %s (%u ms)", path.c_str(), (unsigned)durationMs);
    }
    return true;
}

void PanicButtonSynth::stopClip()
{
    if (_clipPlaying)
        finishClip();
}

/// @brief Release the clip voice and close its file (the clip ended, was stopped or is replaced)
void PanicButtonSynth::finishClip()
{
    _synth.noteOff(_clipVoice);
    _synth.stopStream(_clipVoice);
    _clipPlaying = false;
    _clipEndMs = 0;
    _clipFading = false;
    _clipNum = 0;
    _lastSoundMs = millis();
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Set a voice up for the current instrument preset
void PanicButtonSynth::applyInstrument(int voice)
{
    // Envelope: attack ms, decay ms, sustain level 0-255, release ms. Pulse width 0-255 (128 = square)
    _synth.setVibrato(voice, 0, 0);
    switch (_instrument)
    {
        default:
        case INST_PIANO:
            _synth.setWave(voice, WAVE_TRIANGLE);
            _synth.setEnv(voice, 3, 600, 60, 300);
            break;
        case INST_ORGAN:
            _synth.setWave(voice, WAVE_SINE);
            _synth.setEnv(voice, 10, 30, 230, 80);
            break;
        case INST_CHIP:
            _synth.setWave(voice, WAVE_PULSE);
            _synth.setPulseWidth(voice, 128);
            _synth.setEnv(voice, 2, 80, 180, 60);
            break;
        case INST_BRASS:
            _synth.setWave(voice, WAVE_SAW);
            _synth.setEnv(voice, 40, 150, 180, 200);
            break;
        case INST_FLUTE:
            _synth.setWave(voice, WAVE_SINE);
            _synth.setEnv(voice, 60, 100, 200, 150);
            _synth.setVibrato(voice, 550, 300);
            break;
        case INST_BASS:
            _synth.setWave(voice, WAVE_PULSE);
            _synth.setPulseWidth(voice, 64);
            _synth.setEnv(voice, 2, 200, 120, 80);
            break;
        case INST_BELL:
            _synth.setWave(voice, WAVE_SINE);
            _synth.setEnv(voice, 1, 1200, 0, 900);
            break;
    }
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Master volume from the volume setting (a % of the configured maximum), within the cap
void PanicButtonSynth::applyMasterVolume()
{
    uint32_t pct = std::min<uint32_t>(_volumePct, _volCapPct);
    _synth.setMasterVolume((uint16_t)((_maxVolume * pct) / 100));
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Amp on/off (SD_MODE)
void PanicButtonSynth::setAmp(bool on)
{
    if (_ampEnPin >= 0)
        gpio_set_level((gpio_num_t)_ampEnPin, on ? 1 : 0);
    _ampOn = on;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Whether a voice is sounding (in any envelope stage but idle)
bool PanicButtonSynth::isVoiceSounding(int voice)
{
    return _synth.isVoiceActive(voice) && (_synth.getEnvState(voice) != ENV_IDLE);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief A note's frequency with the current bend (centi-Hz)
uint32_t PanicButtonSynth::voiceCentiHz(uint8_t note) const
{
    return (uint32_t)lroundf(noteToCentiHz(note) * powf(2.0f, _bendCents / 1200.0f));
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Bend and vibrato for a sounding voice: its frequency from its note and the bend, and the vibrato setting
///        (if 0 the instrument preset's own vibrato is kept). Vibrato depth is relative to the note, so it sounds the
///        same at any pitch: 100% is about a semitone either way, at 5.5 Hz
void PanicButtonSynth::applyBendAndVibrato(int voice)
{
    uint8_t note = _voiceNote[voice];
    if (note == 0)
        return;
    uint32_t freq = voiceCentiHz(note);
    _synth.setFrequency(voice, freq);
    if (_vibratoPct > 0)
        _synth.setVibrato(voice, 550, (uint32_t)(((uint64_t)freq * _vibratoPct * 6) / 10000));
    else if (_instrument != INST_FLUTE)
        _synth.setVibrato(voice, 0, 0);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief MIDI note to frequency in centi-Hz (A4 = note 69 = 440 Hz)
uint32_t PanicButtonSynth::noteToCentiHz(uint8_t note)
{
    return (uint32_t)lroundf(44000.0f * powf(2.0f, ((int)note - 69) / 12.0f));
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Form the status bytes (layout matches resp in getDeviceTypeRecord):
///        notes[N], levels[N], active (uint16 LE), instrument, volume %, velocity, render load %, amp on
void PanicButtonSynth::formStatus(std::vector<uint8_t>& status) const
{
    status.clear();
    status.reserve(statusDataLen());
    uint16_t activeMask = 0;
    for (uint32_t v = 0; v < _numVoices; v++)
        status.push_back(_voiceNote[v]);
    for (uint32_t v = 0; v < _numVoices; v++)
    {
        // getEnv8Bit/isVoiceActive aren't const in the engine
        ESP32Synth& synth = const_cast<ESP32Synth&>(_synth);
        bool sounding = synth.isVoiceActive(v) && (synth.getEnvState(v) != ENV_IDLE);
        status.push_back(sounding ? synth.getEnv8Bit(v) : 0);
        if (sounding && (v < 16))
            activeMask |= (1 << v);
    }
    status.push_back(activeMask & 0xff);
    status.push_back(activeMask >> 8);
    status.push_back(_instrument);
    status.push_back(_volumePct);
    status.push_back(_velocity);
    status.push_back(const_cast<ESP32Synth&>(_synth).getRenderLoadPct());
    status.push_back(_ampOn ? 1 : 0);
    status.push_back((uint16_t)_bendCents & 0xff);
    status.push_back((uint16_t)_bendCents >> 8);
    status.push_back(_vibratoPct);
    status.push_back(_clipPlaying ? _clipNum : 0);
    uint16_t clipMs = _clipPlaying ? (uint16_t)std::min<uint32_t>(millis() - _clipStartMs, 65535) : 0;
    status.push_back(clipMs & 0xff);
    status.push_back(clipMs >> 8);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Status JSON (as other direct-connect devices: hex of timestamp + status)
String PanicButtonSynth::getStatusJSON() const
{
    std::vector<uint8_t> data;
    uint16_t timeVal = (uint16_t)(_statusChangeMs & 0xFFFF);
    data.push_back(timeVal >> 8);
    data.push_back(timeVal & 0xff);
    data.insert(data.end(), _status.begin(), _status.end());
    return "{\"" + String(getDeviceID().getAddress()) + "\":{\"x\":\"" + Raft::getHexStr(data.data(), data.size()) +
            "\",\"_i\":\"" + String(getDeviceTypeIndex()) + "\"}}";
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Status binary (devbin)
std::vector<uint8_t> PanicButtonSynth::getStatusBinary() const
{
    std::vector<uint8_t> data;
    uint16_t timeVal = (uint16_t)(_statusChangeMs & 0xFFFF);
    data.push_back(timeVal >> 8);
    data.push_back(timeVal & 0xff);
    data.insert(data.end(), _status.begin(), _status.end());
    std::vector<uint8_t> binBuf;
    genBinaryDataMsg(binBuf, getDeviceTypeIndex(), _synthReady ? DeviceOnlineState::ONLINE : DeviceOnlineState::OFFLINE, 0, data);
    return binBuf;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Debug JSON
String PanicButtonSynth::getDebugJSON(bool includeBraces) const
{
    char buf[260];
    snprintf(buf, sizeof(buf), R"("ready":%d,"voices":%d,"inst":%d,"vol":%d,"volCap":%d,"amp":%d,"loadPct":%d,"clips":%d,"clip":%d,"clipsPlayed":%u,"clipFails":%u,"underruns":%u)",
                _synthReady, (int)_numVoices, _instrument, _volumePct, _volCapPct, _ampOn,
                const_cast<ESP32Synth&>(_synth).getRenderLoadPct(), (int)_clipNames.size(), _clipPlaying ? _clipNum : 0,
                (unsigned)_clipsPlayed, (unsigned)_clipFails, (unsigned)const_cast<ESP32Synth&>(_synth).getStreamUnderruns());
    return includeBraces ? "{" + String(buf) + "}" : String(buf);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Device info timestamp - changes when the status changes (triggers publishing)
uint32_t PanicButtonSynth::getDeviceInfoTimestampMs(bool includeElemOnlineStatusChanges, bool includePollDataUpdates) const
{
    return _statusChangeMs;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Device type record: status attributes and actions (array sizes follow the configured voices)
bool PanicButtonSynth::getDeviceTypeRecord(DeviceTypeRecordDynamic& devTypeRec) const
{
    unsigned n = _numVoices;
    unsigned b = statusDataLen();

    // Clip actions: play (a clip by number: the files in the clips folder in name order; by name through
    // devman/cmdjson {"device":"synth","play":"<name>"}) and stopClip
    String clipActions;
    if (_clipVoice >= 0)
        clipActions = R"~(,{"n":"play","t":"B","w":"20","r":[1,255],"desc":"Play a sound clip by its number in the clips folder (name order)"},{"n":"stopClip","w":"21","desc":"Stop the clip"})~";
    std::vector<char> infoJson(3000 + clipActions.length());
    snprintf(infoJson.data(), infoJson.size(),
        R"~({"name":"PanicButton Synth","desc":"Synthesiser (speaker)","manu":"Rob Dobson","type":"PanicButtonSynth","clas":["SND"],)~"
        R"~("resp":{"b":%u,"a":[)~"
            R"~({"n":"notes","t":"B[%u]","r":[0,127],"f":"d","o":"uint8","vs":false},)~"
            R"~({"n":"levels","t":"B[%u]","r":[0,255],"f":"d","o":"uint8","vs":false},)~"
            R"~({"n":"active","t":"<H","f":"04x","o":"uint16","vs":false},)~"
            R"~({"n":"instrument","t":"B","r":[0,%u],"f":"d","o":"uint8"},)~"
            R"~({"n":"volume","t":"B","u":"%%","r":[0,100],"f":"d","o":"uint8"},)~"
            R"~({"n":"velocity","t":"B","r":[1,127],"f":"d","o":"uint8"},)~"
            R"~({"n":"loadPct","t":"B","u":"%%","r":[0,100],"f":"d","o":"uint8"},)~"
            R"~({"n":"amp","t":"B","r":[0,1],"f":"b","o":"bool"},)~"
            R"~({"n":"bend","t":"<h","u":"cents","r":[-1200,1200],"f":"d","o":"int16"},)~"
            R"~({"n":"vibrato","t":"B","u":"%%","r":[0,100],"f":"d","o":"uint8"},)~"
            R"~({"n":"clip","t":"B","r":[0,255],"f":"d","o":"uint8","desc":"Clip playing (number in the clips folder, 0 none)"},)~"
            R"~({"n":"clipMs","t":"<H","u":"ms","r":[0,65535],"f":"d","o":"uint16","vs":false,"desc":"How far into the clip"})~"
        R"~(]},)~"
        R"~("actions":[)~"
            R"~({"n":"noteOn","t":"B","w":"01","r":[0,127],"d":60,"desc":"Play a note (MIDI number: 60 is middle C)",)~"
                R"~("vt":"keyboard","vo":{"lowNote":48,"numKeys":25,"noteOffAction":"noteOff","glideAction":"glide",)~"
                R"~("instrumentAction":"instrument","notesAttr":"notes","levelsAttr":"levels"}},)~"
            R"~({"n":"noteOff","t":"B","w":"02","r":[0,127],"d":60,"desc":"Stop a note"},)~"
            R"~({"n":"allOff","w":"03","desc":"Stop all notes"},)~"
            R"~({"n":"glide","t":"B","w":"04","r":[0,127],"d":64,"desc":"Slide the last note to this note (or play it)"},)~"
            R"~({"n":"velocity","t":"B","w":"06","r":[1,127],"d":100,"desc":"How hard the next notes are played"},)~"
            R"~({"n":"glideMs","t":"<H","w":"07","r":[0,2000],"d":150,"desc":"Glide time (ms)"},)~"
            R"~({"n":"instrument","t":"B","w":"10","r":[0,%u],"d":0,"desc":"Instrument",)~"
                R"~("map":{"piano":"1000","organ":"1001","chip":"1002","brass":"1003","flute":"1004","bass":"1005","bell":"1006"}},)~"
            R"~({"n":"volume","t":"B","w":"11","r":[0,100],"d":60,"desc":"Volume (%% of the maximum)"},)~"
            R"~({"n":"bend","t":"<h","w":"08","r":[-1200,1200],"d":0,"desc":"Bend all notes (cents: 100 is a semitone)"},)~"
            R"~({"n":"vibrato","t":"B","w":"09","r":[0,100],"d":0,"desc":"Vibrato depth (%%)"}%s)~"
        R"~(]})~",
        b, n, n, (unsigned)(INST_COUNT - 1), (unsigned)(INST_COUNT - 1), clipActions.c_str());

    devTypeRec = DeviceTypeRecordDynamic(getConfiguredDeviceType().c_str(), "", "", "", "", b, infoJson.data(), nullptr);
    return true;
}
