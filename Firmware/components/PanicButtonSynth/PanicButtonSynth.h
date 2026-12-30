////////////////////////////////////////////////////////////////////////////////
//
// PanicButtonSynth.h
//
// The PanicButton's audio synth as a Raft device (static, created from DevMan.Devices
// with "class": "PanicButtonSynth"). Wraps ESP32Synth (MIT, danilogcrf2-oss) driving
// the MAX98357A I2S amp.
//
// Actions are binary commands, encoded like an I2C device's (an opcode then
// packed values) so that device type record actions, raftjs, and later
// RaftScript uses the same path (devman/cmdraw -> sendCmdBinary).
// Status (notes and envelope levels per voice, settings, render load) is
// published as devbin/devjson.
//
////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <vector>
#include "RaftDevice.h"
#include "RaftJsonNVS.h"
#include "ESP32Synth.h"

class PanicButtonSynth : public RaftDevice
{
public:
    PanicButtonSynth(const char* pDeviceClassName, const char* pConfigStr);
    virtual ~PanicButtonSynth();

    // Create function (for the device factory)
    static RaftDevice* create(const char* pClassName, const char* pDevConfigJson)
    {
        return new PanicButtonSynth(pClassName, pDevConfigJson);
    }

    // RaftDevice overrides
    virtual void setup() override;
    virtual void loop() override;
    virtual String getStatusJSON() const override;
    virtual std::vector<uint8_t> getStatusBinary() const override;
    virtual String getDebugJSON(bool includeBraces) const override;
    virtual uint32_t getDeviceInfoTimestampMs(bool includeElemOnlineStatusChanges, bool includePollDataUpdates) const override;
    virtual bool getDeviceTypeRecord(DeviceTypeRecordDynamic& devTypeRec) const override;
    virtual String getConfiguredDeviceType() const override { return "PanicButtonSynth"; }
    virtual RaftRetCode sendCmdBinary(uint32_t formatCode, const uint8_t* pData, uint32_t dataLen) override;
    virtual RaftRetCode sendCmdJSON(const char* jsonCmd) override;      // {"play":"<clip>"}, {"stopClip":1}
    // Named values: idleMs (ms since a note last sounded), volume (the setting, %), volCapPct (a cap on the volume, %
    // of the maximum, set by PanicButtonPower at low battery)
    virtual double getNamedValue(const char* pParam, bool& isFresh) const override;
    virtual bool setNamedValue(const char* pParam, double value) override;

    // Command opcodes (first byte of a binary command = an action's "w")
    static constexpr uint8_t CMD_NOTE_ON = 0x01;        // note (MIDI 0-127)
    static constexpr uint8_t CMD_NOTE_OFF = 0x02;       // note (MIDI 0-127)
    static constexpr uint8_t CMD_ALL_OFF = 0x03;        // -
    static constexpr uint8_t CMD_GLIDE = 0x04;          // note: slide the newest sounding voice to it (or start it)
    static constexpr uint8_t CMD_VELOCITY = 0x06;       // velocity (1-127) for following noteOn/glide
    static constexpr uint8_t CMD_GLIDE_MS = 0x07;       // glide time ms (uint16 LE)
    static constexpr uint8_t CMD_BEND = 0x08;           // pitch bend cents (int16 LE, -1200..1200) for all notes
    static constexpr uint8_t CMD_VIBRATO = 0x09;        // vibrato depth % (0-100) for all notes
    static constexpr uint8_t CMD_INSTRUMENT = 0x10;     // instrument preset index
    static constexpr uint8_t CMD_VOLUME = 0x11;         // volume % (0-100) of the configured maximum
    static constexpr uint8_t CMD_PLAY_CLIP = 0x20;      // clip number (1..N, the files in clipDir in name order)
    static constexpr uint8_t CMD_STOP_CLIP = 0x21;      // -

    // Sound clips (C++ API for the mode engine; the actions use the same): WAV files (16-bit PCM or IMA ADPCM, mono
    // preferred) in the clipDir folders (a comma-separated list, the first folder with a name wins, e.g.
    // "/sd/clips,/local/clips"), streamed by the engine on a voice reserved for them. A clip can be played in part:
    // from startMs to endMs (0 = the end of the file) with a fade of fadeMs before the end, so a full track on the
    // SD card also serves as a short hook. nameOrPath is a clip name or, starting with "/", a file path
    bool playClip(const String& name);
    bool playClip(uint32_t clipNum);
    bool playClip(const String& nameOrPath, uint32_t startMs, uint32_t endMs, uint32_t fadeMs = DEFAULT_CLIP_FADE_MS);
    bool playClipPath(const String& path, uint32_t startMs = 0, uint32_t endMs = 0, uint32_t fadeMs = DEFAULT_CLIP_FADE_MS);  // reported as clip 255
    void stopClip();
    static constexpr uint32_t DEFAULT_CLIP_FADE_MS = 400;
    bool isClipPlaying() const { return _clipPlaying; }
    int clipNumber(const String& name) const;
    const std::vector<String>& clipNames() const { return _clipNames; }

    // Instrument presets
    enum Instrument : uint8_t
    {
        INST_PIANO = 0,
        INST_ORGAN,
        INST_CHIP,
        INST_BRASS,
        INST_FLUTE,
        INST_BASS,
        INST_BELL,
        INST_COUNT
    };

private:
    // Engine
    ESP32Synth _synth;
    bool _synthReady = false;

    // Config
    int _bckPin = 0;
    int _wsPin = 10;
    int _dataPin = 3;
    int _ampEnPin = 9;
    int _i2sPort = 1;
    int _renderCore = 0;
    uint32_t _sampleRate = 32000;
    uint32_t _numVoices = 8;
    uint32_t _maxVolume = 160;          // master volume cap (0-255) - no action can exceed it
    uint32_t _pubMs = 50;
    uint32_t _ampIdleOffMs = 3000;

    // Settings (changed by actions)
    uint8_t _velocity = 100;
    uint16_t _glideMs = 150;
    uint8_t _instrument = INST_PIANO;
    uint8_t _volumePct = 60;
    uint8_t _volCapPct = 100;
    bool _saveVolume = false;           // the volume setting is kept in NVS (config "saveVolume")
    RaftJsonNVS _savedSettings{"panicsynth"};
    int16_t _bendCents = 0;
    uint8_t _vibratoPct = 0;

    // Voice state (MIDI note per voice, 0 = none; when each was started)
    std::vector<uint8_t> _voiceNote;
    std::vector<uint32_t> _voiceStartMs;
    int _newestVoice = -1;

    // Amp control
    bool _ampOn = false;
    uint32_t _lastSoundMs = 0;

    // Clips: the files found in the clipDir folders at setup (name without .wav, sorted, with the path of each),
    // the reserved voice, what is playing
    String _clipDir = "/local/clips";
    std::vector<String> _clipDirs;
    std::vector<String> _clipNames;
    std::vector<String> _clipPaths;
    int _clipVoice = -1;
    bool _clipPlaying = false;
    uint8_t _clipNum = 0;               // 1..N while a clip plays (or is finishing), 0 none
    uint32_t _clipStartMs = 0;
    uint32_t _clipsPlayed = 0;
    uint32_t _clipFails = 0;
    uint32_t _clipScanRetries = 0;      // the file systems may mount after setup: the folders are scanned again
    bool _clipDirMissing = false;       // a clip folder was not there at the last scan
    bool _rescanWanted = false;         // {"rescan":1} (after an upload): the folders are scanned again in loop()
    uint32_t _clipEndMs = 0;            // part of a clip: stop at this position (0 = the end)
    uint32_t _clipFadeMs = 0;           // fade this long before the end
    bool _clipFading = false;
    void scanClips();
    void finishClip();

    // Published status (formed in loop(), so getStatus*() are consistent and cheap)
    std::vector<uint8_t> _status;
    uint32_t _statusChangeMs = 0;
    uint32_t _lastStatusCheckMs = 0;

    // Helpers
    void formStatus(std::vector<uint8_t>& status) const;
    int allocVoice(uint8_t note);
    void applyInstrument(int voice);
    void startNote(uint8_t note);
    void stopNote(uint8_t note);
    void glideTo(uint8_t note);
    void allNotesOff();
    void setAmp(bool on);
    void applyMasterVolume();
    void applyBendAndVibrato(int voice);
    uint32_t voiceCentiHz(uint8_t note) const;
    bool isVoiceSounding(int voice);
    static uint32_t noteToCentiHz(uint8_t note);
    uint32_t statusDataLen() const { return 2 * _numVoices + 13; }

    static constexpr const char* MODULE_PREFIX = "PanicButtonSynth";
    static constexpr uint32_t MAX_NUM_VOICES = MAX_VOICES;
};
