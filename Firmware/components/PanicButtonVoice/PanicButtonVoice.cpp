////////////////////////////////////////////////////////////////////////////////
//
// PanicButtonVoice.cpp
//
// Press-to-talk voice assist - see PanicButtonVoice.h (and its privacy note)
//
////////////////////////////////////////////////////////////////////////////////

#include "PanicButtonVoice.h"
#include <algorithm>
#include <math.h>
#include <unistd.h>
#include <sys/stat.h>
#include "RaftUtils.h"
#include "RaftJson.h"
#include "DeviceManager.h"
#include "DeviceTypeRecordDynamic.h"
#include "PanicButtonMic.h"
#include "PanicButtonSynth.h"
#include "HomeLink.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "driver/gpio.h"

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
PanicButtonVoice::PanicButtonVoice(const char* pDeviceClassName, const char* pConfigStr)
    : RaftDevice(pDeviceClassName, pConfigStr)
{
}

PanicButtonVoice::~PanicButtonVoice()
{
    _capStop = true;
    wipeBuffer();
    if (_pBuf)
        heap_caps_free(_pBuf);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Setup: config and the audio buffer
void PanicButtonVoice::setup()
{
    RaftDevice::setup();
    _micDevice = deviceConfig.getString("mic", _micDevice.c_str());
    _synthDevice = deviceConfig.getString("synth", _synthDevice.c_str());
    _ledsDevice = deviceConfig.getString("leds", _ledsDevice.c_str());
    _ledsSeg = deviceConfig.getString("ledsSeg", _ledsSeg.c_str());
    _clkPin = deviceConfig.getInt("clkPin", _clkPin);
    _dataPin = deviceConfig.getInt("dataPin", _dataPin);
    _i2sPort = deviceConfig.getInt("i2sPort", _i2sPort);
    _rightSlot = deviceConfig.getBool("rightSlot", _rightSlot);
    _dsr16 = deviceConfig.getBool("dsr16", _dsr16);
    _sampleRate = std::clamp<uint32_t>(deviceConfig.getLong("sampleRate", _sampleRate), 8000, 16000);
    _maxCaptureMs = std::clamp<uint32_t>(deviceConfig.getLong("maxCaptureMs", _maxCaptureMs), 1000, 10000);
    _silenceMs = std::clamp<uint32_t>(deviceConfig.getLong("silenceMs", _silenceMs), 200, 5000);
    _minSpeechMs = deviceConfig.getLong("minSpeechMs", _minSpeechMs);
    _floorMin = std::clamp<uint32_t>(deviceConfig.getLong("floorMin", _floorMin), 1, 1000);
    _gainTarget = std::clamp<uint32_t>(deviceConfig.getLong("gainTarget", _gainTarget), 0, 30000);
    _gainMax = std::clamp<float>(deviceConfig.getDouble("gainMax", _gainMax), 1.0f, 1000.0f);
    _startRatio = std::max<float>(1.5f, deviceConfig.getDouble("startRatio", _startRatio));
    _endRatio = std::max<float>(1.1f, deviceConfig.getDouble("endRatio", _endRatio));
    _promptClip = deviceConfig.getString("prompt", _promptClip.c_str());
    _wakeClip = deviceConfig.getString("wakeClip", _wakeClip.c_str());
    _teaseClip = deviceConfig.getString("tease", _teaseClip.c_str());
    _doneClip = deviceConfig.getString("done", _doneClip.c_str());
    _offlineClip = deviceConfig.getString("offline", _offlineClip.c_str());
    _nothingClip = deviceConfig.getString("nothing", _nothingClip.c_str());
    _teasePct = std::min<uint32_t>(100, deviceConfig.getLong("teasePct", _teasePct));
    _lang = deviceConfig.getString("lang", _lang.c_str());
    _ttsEnable = deviceConfig.getBool("tts", _ttsEnable);
    _ttsCache = deviceConfig.getString("ttsCache", _ttsCache.c_str());
    _trimMs = std::min<uint32_t>(deviceConfig.getLong("trimMs", _trimMs), 2000);
    _pubMs = std::clamp<uint32_t>(deviceConfig.getLong("pubMs", _pubMs), 50, 5000);
    _modesDevice = deviceConfig.getString("modes", _modesDevice.c_str());

    // The audio buffer, in PSRAM (the capture cap is a hard limit on what can ever be recorded)
    _bufCapSamples = _sampleRate * _maxCaptureMs / 1000;
    _pBuf = (uint8_t*)heap_caps_malloc(WAV_HEADER_LEN + _bufCapSamples * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!_pBuf)
    {
        LOG_E(MODULE_PREFIX, "setup no PSRAM for the %u-byte audio buffer: voice assist disabled", (unsigned)(_bufCapSamples * 2));
    }
    else
        wipeBuffer();

    formStatus(_status);
    _statusChangeMs = millis();
    LOG_I(MODULE_PREFIX, "setup mic %s synth %s leds %s/%s pdm clk %d data %d port %d rate %d maxCaptureMs %d silenceMs %d tts %d lang %s teasePct %d buf %s",
                _micDevice.c_str(), _synthDevice.c_str(), _ledsDevice.c_str(), _ledsSeg.c_str(), _clkPin, _dataPin, _i2sPort,
                (int)_sampleRate, (int)_maxCaptureMs, (int)_silenceMs, _ttsEnable, _lang.c_str(), _teasePct, _pBuf ? "ok" : "NONE");
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief The other devices (looked up once they exist)
void PanicButtonVoice::findDevices()
{
    if (!_pDeviceManager)
        return;
    if (!_pMic)
    {
        RaftDevice* pDev = _pDeviceManager->getDevice(_micDevice);
        if (pDev && (pDev->getDeviceClassName() == "PanicButtonMic"))
            _pMic = static_cast<PanicButtonMic*>(pDev);
    }
    if (!_pSynth)
    {
        RaftDevice* pDev = _pDeviceManager->getDevice(_synthDevice);
        if (pDev && (pDev->getDeviceClassName() == "PanicButtonSynth"))
            _pSynth = static_cast<PanicButtonSynth*>(pDev);
    }
    if (!_pLeds)
        _pLeds = _pDeviceManager->getDevice(_ledsDevice);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Loop: the request state machine
void PanicButtonVoice::loop()
{
    uint32_t nowMs = millis();
    uint32_t inStateMs = nowMs - _stateStartMs;
    switch (_state)
    {
        case STATE_IDLE:
            break;

        case STATE_PROMPT:
            // The prompt clip (or 300 ms if there is none), then the microphone handover
            if ((inStateMs > 300) && !clipPlaying())
            {
                if (_sayOnly)
                {
                    setState(STATE_TTS_URL);
                    sendTtsUrl(_sayText);
                }
                else
                {
                    if (_pMic)
                        _pMic->suspend();
                    setState(STATE_MIC_HANDOVER);
                }
            }
            else if (inStateMs > 6000)
            {
                finish(RESULT_ERROR);
            }
            break;

        case STATE_MIC_HANDOVER:
            if (!_pMic || _pMic->isSuspended() || (inStateMs > 1500))
            {
                if (_pMic && !_pMic->isSuspended())
                    LOG_W(MODULE_PREFIX, "mic didn't release I2S in time - trying anyway");
                startCapture();
            }
            break;

        case STATE_CAPTURE:
            if (_capDone)
            {
                _capTask = nullptr;
                if (_recordPath.length())
                {
                    // A raw recording: the WAV to its file, nothing sent anywhere
                    bool ok = !_capError && (_pcmSamples > 0);
                    if (ok)
                    {
                        writeWavHeader(_pcmSamples);
                        FILE* pF = fopen(_recordPath.c_str(), "wb");
                        size_t len = WAV_HEADER_LEN + _pcmSamples * 2;
                        ok = pF && (fwrite(_pBuf, 1, len, pF) == len);
                        if (pF)
                            fclose(pF);
                    }
                    LOG_I(MODULE_PREFIX, "recorded %u ms to %s%s", (unsigned)(_pcmSamples * 1000 / _sampleRate), _recordPath.c_str(), ok ? "" : " FAILED");
                    wipeBuffer();
                    _recordPath = "";
                    _recordMs = 0;
                    finish(ok ? RESULT_DONE : RESULT_ERROR);
                }
                else if (_capError)
                {
                    LOG_W(MODULE_PREFIX, "capture failed (%d)", _capError);
                    finish(RESULT_ERROR);
                }
                else if (!_capSpeechHeard || (_pcmSamples < _sampleRate * _minSpeechMs / 1000))
                {
                    LOG_I(MODULE_PREFIX, "nothing heard (%u samples, floor %u)", (unsigned)_pcmSamples, (unsigned)_capFloor);
                    wipeBuffer();
                    playClip(_nothingClip);
                    leds(R"("rgb":"ff8000")");
                    finish(RESULT_NOTHING_HEARD);
                }
                else if (_teasePct && ((esp_random() % 100) < _teasePct))
                {
                    LOG_I(MODULE_PREFIX, "teasing (teasePct %d): the request isn't sent", _teasePct);
                    wipeBuffer();
                    playClip(_teaseClip);
                    leds(R"("rgb":"ff8000")");
                    finish(RESULT_TEASE);
                }
                else
                {
                    sendStt();
                }
            }
            else if (inStateMs > _maxCaptureMs + 2000)
            {
                LOG_W(MODULE_PREFIX, "capture task didn't finish");
                _capStop = true;
                finish(RESULT_ERROR);
            }
            break;

        case STATE_STT:
            if (_reqDone)
            {
                wipeBuffer();
                if (_assist)
                {
                    onAssistResponse();
                    break;
                }
                if (!_reqOk)
                {
                    LOG_W(MODULE_PREFIX, "stt failed: %s %d %s", _reqError.c_str(), _reqStatus, _reqBody.substring(0, 120).c_str());
                    playClip(_offlineClip);
                    leds(R"("pattern":"Flash","params":{"c":"ff0000","n":2,"onMs":150,"offMs":150})");
                    finish(RESULT_OFFLINE);
                    break;
                }
                RaftJson resp(_reqBody);
                _heardText = resp.getString("text", "");
                String result = resp.getString("result", "");
                LOG_I(MODULE_PREFIX, "heard: \"%s\" (%s)", _heardText.c_str(), result.c_str());
                if ((_heardText.length() == 0) || ((result.length() > 0) && !result.equalsIgnoreCase("success")))
                {
                    playClip(_nothingClip);
                    leds(R"("rgb":"ff8000")");
                    finish(RESULT_NOTHING_HEARD);
                    break;
                }
                sendConverse(_heardText);
            }
            else if (inStateMs > 25000)
            {
                HomeLink::instance()->cancelRequest(_reqId);
                wipeBuffer();
                finish(RESULT_ERROR);
            }
            break;

        case STATE_CONVERSE:
            if (_reqDone)
            {
                if (!_reqOk)
                {
                    LOG_W(MODULE_PREFIX, "conversation failed: %s %d", _reqError.c_str(), _reqStatus);
                    playClip(_offlineClip);
                    finish(RESULT_OFFLINE);
                    break;
                }
                RaftJson resp(_reqBody);
                String type = resp.getString("response/response_type", "");
                _replyText = resp.getString("response/speech/plain/speech", "");
                LOG_I(MODULE_PREFIX, "reply (%s): \"%s\"", type.c_str(), _replyText.c_str());
                if (type.equalsIgnoreCase("error") || (_replyText.length() == 0))
                {
                    // HA couldn't do it: the tease
                    playClip(_teaseClip);
                    leds(R"("rgb":"ff8000")");
                    finish(RESULT_TEASE);
                    break;
                }
                _lastResult = type.equalsIgnoreCase("query_answer") ? RESULT_ANSWER : RESULT_DONE;
                if (_ttsEnable && HomeLink::instance() && HomeLink::instance()->getSetting("tts").length())
                {
                    setState(STATE_TTS_URL);
                    sendTtsUrl(_replyText);
                }
                else
                {
                    playClip(_doneClip);
                    leds(R"("rgb":"00ff00")");
                    setState(STATE_REPLY);
                }
            }
            else if (inStateMs > 20000)
            {
                HomeLink::instance()->cancelRequest(_reqId);
                finish(RESULT_ERROR);
            }
            break;

        case STATE_TTS_URL:
            if (_reqDone)
            {
                String path = _reqOk ? RaftJson(_reqBody).getString("path", "") : "";
                if (path.length() == 0)
                {
                    LOG_W(MODULE_PREFIX, "tts url failed: %s %d %s", _reqError.c_str(), _reqStatus, _reqBody.substring(0, 120).c_str());
                    playClip(_sayOnly ? _offlineClip : _doneClip);
                    setState(STATE_REPLY);
                    break;
                }
                sendTtsGet(path);
            }
            else if (inStateMs > 20000)
            {
                HomeLink::instance()->cancelRequest(_reqId);
                playClip(_doneClip);
                setState(STATE_REPLY);
            }
            break;

        case STATE_TTS_GET:
            if (_reqDone)
            {
                bool played = false;
                bool gotFile = _reqOk && (_reqFileLen > WAV_HEADER_LEN);
                if (_ttsPartPath.length())
                {
                    // A cache entry: only a whole download becomes one
                    if (!gotFile || (rename(_ttsPartPath.c_str(), _ttsPlayPath.c_str()) != 0))
                    {
                        unlink(_ttsPartPath.c_str());
                        gotFile = false;
                    }
                    _ttsPartPath = "";
                }
                if (gotFile && _pSynth)
                    played = _pSynth->playClipPath(_ttsPlayPath.length() ? _ttsPlayPath : _ttsFile);
                if (!played)
                {
                    LOG_W(MODULE_PREFIX, "tts download/play failed: %s %d len %u", _reqError.c_str(), _reqStatus, (unsigned)_reqFileLen);
                    playClip(_doneClip);
                }
                leds(R"("rgb":"00ff00")");
                setState(STATE_REPLY);
            }
            else if (inStateMs > 20000)
            {
                HomeLink::instance()->cancelRequest(_reqId);
                playClip(_doneClip);
                setState(STATE_REPLY);
            }
            break;

        case STATE_REPLY:
            if (((inStateMs > 200) && !clipPlaying()) || (inStateMs > 60000))
                finish(_sayOnly ? RESULT_DONE : _lastResult);
            break;

        case STATE_FINISH:
            // Give the clip the moment it needs to start, then idle
            if (inStateMs > 50)
                setState(STATE_IDLE);
            break;
    }

    // Status
    if (!Raft::isTimeout(nowMs, _lastStatusCheckMs, _pubMs))
        return;
    _lastStatusCheckMs = nowMs;
    std::vector<uint8_t> status;
    formStatus(status);
    if (status != _status)
    {
        _status.swap(status);
        _statusChangeMs = nowMs;
    }
}

void PanicButtonVoice::setState(State state)
{
    _state = state;
    _stateStartMs = millis();
    _reqDone = false;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Start a request
bool PanicButtonVoice::ask()
{
    findDevices();
    if (_state != STATE_IDLE)
        return false;
    if (!_pBuf)
        return false;
    _requestCount++;
    _sayOnly = false;
    _heardText = "";
    _replyText = "";
    _lastIntent = "";
    _lastResult = RESULT_NONE;
    HomeLink* pHome = HomeLink::instance();
    // The backend: the assistant service when its URL is set (not polled, so a failure shows after the request),
    // otherwise Home Assistant, which must be online
    _assist = pHome && pHome->assistConfigured();
    if (!pHome || (!_assist && (!pHome->isConfigured() || !pHome->isOnline())))
    {
        LOG_I(MODULE_PREFIX, "ask: home link %s", !pHome ? "missing" : !pHome->isConfigured() ? "not configured" : "offline");
        leds(R"("pattern":"Flash","params":{"c":"ff0000","n":2,"onMs":150,"offMs":150})");
        playClip(_offlineClip);
        _lastResult = RESULT_OFFLINE;
        setState(STATE_REPLY);
        return true;
    }
    leds(R"("rgb":"0000ff")");
    playClip(_wakeAsk ? _wakeClip : _promptClip);
    _wakeAsk = false;
    setState(STATE_PROMPT);
    if (_assist)
        warmAssist();
    return true;
}

/// @brief Open the connection to the assistant service while the prompt plays and the owner speaks (a GET of
///        /health; HomeLink keeps the connection), so the recording's POST skips the TLS handshake, about 2.5 s,
///        and a Lambda that was cold has started by then. HomeLink's task is below the capture task's priority
void PanicButtonVoice::warmAssist()
{
    HomeLink* pHome = HomeLink::instance();
    HomeLink::Request req;
    req.path = pHome->assistUrl() + "/health";
    pHome->assistAuth(req);
    req.respMax = 512;
    req.timeoutMs = 8000;
    pHome->request(std::move(req), [](const HomeLink::Response& resp) {
        LOG_I(MODULE_PREFIX, "assist warm: %s HTTP %d in %u ms", resp.ok ? "ok" : resp.error.c_str(), resp.status, (unsigned)resp.durationMs);
    });
}

/// @brief The microphone raw to a WAV file (DC removed, no gain, no speech detection), for the wake word work:
///        the PC plays known audio at the button and fetches what it heard (/files/local/...). Nothing is sent
bool PanicButtonVoice::recordFile(const String& path, uint32_t ms)
{
    findDevices();
    if ((_state != STATE_IDLE) || !_pBuf)
        return false;
    _recordPath = path;
    _recordMs = std::clamp<uint32_t>(ms, 500, _maxCaptureMs);
    _requestCount++;
    _sayOnly = false;
    _heardText = "";
    _replyText = "";
    _lastIntent = "";
    _lastResult = RESULT_NONE;
    _assist = false;
    wipeBuffer();
    leds(R"("rgb":"400040")");
    if (_pMic)
        _pMic->suspend();
    setState(STATE_MIC_HANDOVER);
    LOG_I(MODULE_PREFIX, "recording %u ms to %s", (unsigned)_recordMs, path.c_str());
    return true;
}

/// @brief As ask(), with a WAV file (16 kHz 16-bit mono PCM, as the capture makes) in place of the microphone:
///        the backend can be tested without anyone speaking (the Voice tab's "send a file")
bool PanicButtonVoice::askFile(const String& path)
{
    findDevices();
    if ((_state != STATE_IDLE) || !_pBuf)
        return false;
    HomeLink* pHome = HomeLink::instance();
    _assist = pHome && pHome->assistConfigured();
    if (!pHome || (!_assist && (!pHome->isConfigured() || !pHome->isOnline())))
    {
        LOG_W(MODULE_PREFIX, "askFile: no backend (assistUrl not set and Home Assistant %s)", pHome && pHome->isConfigured() ? "offline" : "not configured");
        return false;
    }
    FILE* pFile = fopen(path.c_str(), "rb");
    if (!pFile)
    {
        LOG_W(MODULE_PREFIX, "askFile: can't open %s", path.c_str());
        return false;
    }
    uint8_t hdr[WAV_HEADER_LEN];
    bool ok = (fread(hdr, 1, WAV_HEADER_LEN, pFile) == WAV_HEADER_LEN) && (memcmp(hdr, "RIFF", 4) == 0) && (memcmp(hdr + 8, "WAVE", 4) == 0);
    uint32_t rate = ok ? (hdr[24] | (hdr[25] << 8) | (hdr[26] << 16) | (hdr[27] << 24)) : 0;
    uint16_t channels = ok ? (hdr[22] | (hdr[23] << 8)) : 0;
    uint16_t bits = ok ? (hdr[34] | (hdr[35] << 8)) : 0;
    uint16_t format = ok ? (hdr[20] | (hdr[21] << 8)) : 0;
    if (!ok || (format != 1) || (channels != 1) || (bits != 16) || (rate != _sampleRate))
    {
        LOG_W(MODULE_PREFIX, "askFile: %s isn't %u Hz 16-bit mono PCM (format %u ch %u bits %u rate %u)", path.c_str(),
                    (unsigned)_sampleRate, format, channels, bits, (unsigned)rate);
        fclose(pFile);
        return false;
    }
    // The samples follow a 44-byte header in a plain WAV (one made by Piper or ffmpeg -c:a pcm_s16le)
    wipeBuffer();
    size_t got = fread(_pBuf + WAV_HEADER_LEN, 1, _bufCapSamples * 2, pFile);
    fclose(pFile);
    _pcmSamples = got / 2;
    _requestCount++;
    _sayOnly = false;
    _heardText = "";
    _replyText = "";
    _lastIntent = "";
    _lastResult = RESULT_NONE;
    LOG_I(MODULE_PREFIX, "askFile: %s, %u ms of audio, to %s", path.c_str(), (unsigned)(_pcmSamples * 1000 / _sampleRate),
                _assist ? "the assistant service" : "Home Assistant");
    leds(R"("rgb":"0000ff")");
    sendStt();
    return true;
}

/// @brief Speak text through the backend's TTS (used by the mode engine's "say" step)
bool PanicButtonVoice::say(const String& text)
{
    findDevices();
    if ((_state != STATE_IDLE) || (text.length() == 0))
        return false;
    HomeLink* pHome = HomeLink::instance();
    if (!pHome || !_ttsEnable)
        return false;
    _assist = pHome->assistConfigured();
    if (!_assist && (!pHome->isOnline() || !pHome->getSetting("tts").length()))
        return false;
    _sayOnly = true;
    _sayText = text;
    _lastResult = RESULT_NONE;
    if (_assist)
    {
        sendAssistTts(text);
        return true;
    }
    setState(STATE_TTS_URL);
    sendTtsUrl(text);
    return true;
}

void PanicButtonVoice::cancel()
{
    if (_state == STATE_IDLE)
        return;
    LOG_I(MODULE_PREFIX, "cancelled in state %d", _state);
    if (_capTask)
        _capStop = true;
    if (_reqId && HomeLink::instance())
        HomeLink::instance()->cancelRequest(_reqId);
    if (_pSynth)
        _pSynth->stopClip();
    wipeBuffer();
    finish(RESULT_CANCELLED);
}

/// @brief End the request: the microphone back to PanicButtonMic, the lights off (the mode engine restores its idle
///        pattern when it sees busy fall), the result recorded
void PanicButtonVoice::finish(Result result)
{
    if (_capTask)
        _capStop = true;
    if (_pMic)
        _pMic->resume();
    if (result != RESULT_NONE)
        _lastResult = result;
    _reqId = 0;
    if (_reqFileLen)
    {
        unlink(_ttsFile.c_str());
        _reqFileLen = 0;
    }
    leds(R"("off":1)");
    setState(STATE_FINISH);
    LOG_I(MODULE_PREFIX, "finished: result %d", _lastResult);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Capture: the task opens the PDM channel and records until silence, the cap or a cancel
void PanicButtonVoice::startCapture()
{
    _pcmSamples = 0;
    _capStop = false;
    _capDone = false;
    _capSpeechHeard = false;
    _capError = 0;
    _capLevel = 0;
    _capPeak = 0;
    leds(R"("pattern":"Breathe","params":{"rgb":"#ff0000","rateMs":1200})");
    BaseType_t rslt = xTaskCreatePinnedToCore(captureEntry, "voiceCap", 4096, this, 6, &_capTask, 0);
    if (rslt != pdPASS)
    {
        _capTask = nullptr;
        _capError = -1;
        _capDone = true;
    }
    setState(STATE_CAPTURE);
}

void PanicButtonVoice::captureEntry(void* pArg)
{
    ((PanicButtonVoice*)pArg)->captureLoop();
    vTaskDelete(nullptr);
}

void PanicButtonVoice::captureLoop()
{
    // PDM RX as PanicButtonMic does it
    i2s_chan_config_t chanCfg = I2S_CHANNEL_DEFAULT_CONFIG(_i2sPort, I2S_ROLE_MASTER);
    chanCfg.dma_desc_num = 6;
    chanCfg.dma_frame_num = 256;
    esp_err_t err = i2s_new_channel(&chanCfg, nullptr, &_rxChan);
    if (err == ESP_OK)
    {
        i2s_pdm_rx_config_t pdmCfg = {};
        pdmCfg.clk_cfg = I2S_PDM_RX_CLK_DEFAULT_CONFIG(_sampleRate);
        pdmCfg.clk_cfg.dn_sample_mode = _dsr16 ? I2S_PDM_DSR_16S : I2S_PDM_DSR_8S;
        pdmCfg.slot_cfg = I2S_PDM_RX_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO);
        pdmCfg.slot_cfg.slot_mask = _rightSlot ? I2S_PDM_SLOT_RIGHT : I2S_PDM_SLOT_LEFT;
        pdmCfg.gpio_cfg.clk = (gpio_num_t)_clkPin;
        pdmCfg.gpio_cfg.din = (gpio_num_t)_dataPin;
        err = i2s_channel_init_pdm_rx_mode(_rxChan, &pdmCfg);
        if (err == ESP_OK)
            err = i2s_channel_enable(_rxChan);
    }
    if (err != ESP_OK)
    {
        LOG_W(MODULE_PREFIX, "capture PDM start failed %s", esp_err_to_name(err));
        if (_rxChan)
        {
            i2s_del_channel(_rxChan);
            _rxChan = nullptr;
        }
        _capError = (int)err;
        _capDone = true;
        return;
    }

    int16_t* pPcm = (int16_t*)(_pBuf + WAV_HEADER_LEN);
    const uint32_t blockSamples = 256;                              // 16 ms at 16 kHz
    uint32_t startMs = millis();
    uint32_t discardBlocks = 8;                                     // the mic's wake-up
    uint32_t floorBlocks = std::max<uint32_t>(1, _floorMs * _sampleRate / 1000 / blockSamples);
    uint32_t floorCount = 0;
    uint32_t floorRms = 0;
    uint32_t lastLoudMs = 0;
    uint32_t speechStartMs = 0;
    uint32_t speechStartSample = 0;     // where the speech began and was last loud, for the trim
    uint32_t lastLoudSample = 0;
    uint32_t peakRms = 0;
    int32_t dcX = 0;                                                // DC blocker state (see below)
    float dcY = 0;
    bool dcSeeded = false;
    while (!_capStop)
    {
        if (_pcmSamples + blockSamples > _bufCapSamples)
            break;
        if (millis() - startMs > _maxCaptureMs)
            break;
        if (_recordMs && (millis() - startMs > _recordMs))
            break;
        size_t bytesRead = 0;
        err = i2s_channel_read(_rxChan, pPcm + _pcmSamples, blockSamples * sizeof(int16_t), &bytesRead, pdMS_TO_TICKS(200));
        if ((err != ESP_OK) || (bytesRead == 0))
            continue;
        uint32_t n = bytesRead / sizeof(int16_t);
        if (!dcSeeded)
        {
            dcX = pPcm[_pcmSamples];                                 // start the DC blocker at the offset, not at zero
            dcSeeded = true;
        }
        if (discardBlocks)
        {
            // The mic's wake-up: run the DC blocker through it so it has settled, keep none of it
            discardBlocks--;
            for (uint32_t i = 0; i < n; i++)
            {
                int32_t x = pPcm[_pcmSamples + i];
                dcY = (float)(x - dcX) + 0.995f * dcY;
                dcX = x;
            }
            memset(pPcm + _pcmSamples, 0, bytesRead);
            continue;
        }
        // Remove the mic's DC offset (a one-pole high pass, about 13 Hz at 16 kHz) in place, then the level of the
        // block. The PDM mic sits several hundred counts off zero: measured as it came, the "noise floor" was ~730
        // in a quiet room and speech at a normal distance added a tenth of that, so nothing ever counted as speech
        uint64_t sumSq = 0;
        for (uint32_t i = 0; i < n; i++)
        {
            int32_t x = pPcm[_pcmSamples + i];
            float y = (float)(x - dcX) + 0.995f * dcY;
            dcX = x;
            dcY = y;
            int32_t s = std::clamp<int32_t>((int32_t)lroundf(y), -32768, 32767);
            pPcm[_pcmSamples + i] = (int16_t)s;
            sumSq += (uint64_t)(s * s);
        }
        uint32_t rms = (uint32_t)sqrt((double)sumSq / n);
        _capLevel = (uint16_t)std::min<uint32_t>(rms, 65535);
        if (rms > peakRms)
        {
            peakRms = rms;
            _capPeak = rms;
        }
        _pcmSamples += n;
        if (_recordMs)
        {
            _capSpeechHeard = true;         // a raw recording: everything is kept as it came (DC removed)
            continue;
        }

        // Noise floor: the quietest block of the first few (the prompt clip's tail and the speaker settling are
        // still in the first ones, and an average would take them as the room), then speech when well above it,
        // end after silence
        if (floorCount < floorBlocks)
        {
            floorRms = floorCount ? std::min<uint32_t>(floorRms, rms) : rms;
            floorCount++;
            _capFloor = floorRms;
            continue;
        }
        uint32_t floorRef = std::max<uint32_t>(floorRms, _floorMin);
        uint32_t nowMs = millis();
        if (!_capSpeechHeard)
        {
            if (rms > floorRef * _startRatio)
            {
                _capSpeechHeard = true;
                speechStartMs = nowMs;
                lastLoudMs = nowMs;
                speechStartSample = _pcmSamples - n;
                lastLoudSample = _pcmSamples;
            }
        }
        else
        {
            if (rms > floorRef * _endRatio)
            {
                lastLoudMs = nowMs;
                lastLoudSample = _pcmSamples;
            }
            else if ((nowMs - lastLoudMs > _silenceMs) && (nowMs - speechStartMs > _minSpeechMs))
                break;
        }
    }
    i2s_channel_disable(_rxChan);
    i2s_del_channel(_rxChan);
    _rxChan = nullptr;
    LOG_I(MODULE_PREFIX, "capture: %u ms, floor %u, peak %u, speech %s", (unsigned)(_pcmSamples * 1000 / _sampleRate),
                (unsigned)floorRms, (unsigned)peakRms, _capSpeechHeard ? "yes" : "no");
    // Leave the mic's clock low until PanicButtonMic starts it again
    if (_clkPin >= 0)
    {
        gpio_reset_pin((gpio_num_t)_clkPin);
        gpio_set_direction((gpio_num_t)_clkPin, GPIO_MODE_OUTPUT);
        gpio_set_level((gpio_num_t)_clkPin, 0);
    }
    if (_capStop)
        _pcmSamples = 0;
    // Keep trimMs either side of the speech: less to upload and to transcribe (the quiet before it, and most of the
    // silenceMs that ended it)
    if (_capSpeechHeard && !_recordMs && _trimMs && (_pcmSamples > 0))
    {
        uint32_t total = _pcmSamples;
        uint32_t margin = _trimMs * _sampleRate / 1000;
        uint32_t from = (speechStartSample > margin + blockSamples) ? (speechStartSample - margin - blockSamples) : 0;
        uint32_t to = std::min<uint32_t>(total, lastLoudSample + margin);
        if ((to > from) && ((from > 0) || (to < total)))
        {
            uint32_t kept = to - from;
            memmove(pPcm, pPcm + from, kept * sizeof(int16_t));
            memset(pPcm + kept, 0, (total - kept) * sizeof(int16_t));
            LOG_I(MODULE_PREFIX, "capture trimmed to %u ms", (unsigned)(kept * 1000 / _sampleRate));
            _pcmSamples = kept;
        }
    }
    // Bring the recording up to a level speech-to-text expects: the mic's PCM is tens of counts for speech across a
    // desk (-60 dBFS), so scale by the loudest block, capped, clipping nothing
    if (_capSpeechHeard && !_recordMs && (_pcmSamples > 0) && (peakRms > 0) && (_gainTarget > 0))
    {
        float gain = std::min<float>((float)_gainTarget / (float)peakRms, _gainMax);
        int32_t maxAbs = 1;
        for (uint32_t i = 0; i < _pcmSamples; i++)
            maxAbs = std::max<int32_t>(maxAbs, abs((int32_t)pPcm[i]));
        gain = std::min<float>(gain, 32000.0f / (float)maxAbs);
        if (gain > 1.0f)
        {
            for (uint32_t i = 0; i < _pcmSamples; i++)
                pPcm[i] = (int16_t)lroundf((float)pPcm[i] * gain);
            LOG_I(MODULE_PREFIX, "capture gain x%.1f", gain);
        }
    }
    _capDone = true;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief The audio buffer: wiped whenever it is no longer needed
void PanicButtonVoice::wipeBuffer()
{
    if (_pBuf)
        memset(_pBuf, 0, WAV_HEADER_LEN + _bufCapSamples * 2);
    _pcmSamples = 0;
}

void PanicButtonVoice::writeWavHeader(uint32_t numSamples)
{
    uint32_t dataLen = numSamples * 2;
    uint8_t* p = _pBuf;
    auto put32 = [&p](uint32_t v) { *p++ = v & 0xff; *p++ = (v >> 8) & 0xff; *p++ = (v >> 16) & 0xff; *p++ = (v >> 24) & 0xff; };
    auto put16 = [&p](uint16_t v) { *p++ = v & 0xff; *p++ = (v >> 8) & 0xff; };
    memcpy(p, "RIFF", 4); p += 4;
    put32(36 + dataLen);
    memcpy(p, "WAVEfmt ", 8); p += 8;
    put32(16);
    put16(1);                   // PCM
    put16(1);                   // mono
    put32(_sampleRate);
    put32(_sampleRate * 2);     // byte rate
    put16(2);                   // block align
    put16(16);                  // bits
    memcpy(p, "data", 4); p += 4;
    put32(dataLen);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief The assistant service: one POST of the WAV; the text, an intent and a reply come back
void PanicButtonVoice::sendAssist()
{
    HomeLink* pHome = HomeLink::instance();
    uint32_t samples = _pcmSamples;
    writeWavHeader(samples);
    HomeLink::Request req;
    req.method = "POST";
    req.path = pHome->assistUrl() + "/assist";
    req.contentType = "audio/wav";
    req.pBinBody = _pBuf;
    req.binLen = WAV_HEADER_LEN + samples * 2;
    req.headers.push_back("X-Assist-Lang: " + _lang);
    // What the mode engine told us ({"modes": "panic,party,...", "mode": "cars"}), so the service's grammar can
    // name the modes and answer "what mode"
    if (_modeNames.length())
        req.headers.push_back("X-Assist-Modes: " + _modeNames);
    if (_modeNow.length())
        req.headers.push_back("X-Assist-Mode: " + _modeNow);
    // The volume level now (1-10, tenths of the synth's setting), so "louder" can be answered with the new level
    if (_pSynth)
    {
        bool fresh = false;
        double pct = _pSynth->getNamedValue("volume", fresh);
        if (fresh)
            req.headers.push_back("X-Assist-Volume: " + String(std::clamp<long>(lround(pct / 10), 1, 10)));
    }
    String mood = pHome->getSetting("mood");
    if (mood.length())
        req.headers.push_back("X-Assist-Mood: " + mood);
    _replyMood = "";
    pHome->assistAuth(req);
    req.respMax = 4096;
    req.timeoutMs = 25000;
    leds(R"("pattern":"Beat","params":{"c":"0000ff","rateMs":400,"onMs":80})");
    setState(STATE_STT);
    LOG_I(MODULE_PREFIX, "assist: sending %u ms of audio to %s", (unsigned)(samples * 1000 / _sampleRate), req.path.c_str());
    _reqId = pHome->request(std::move(req), [this](const HomeLink::Response& resp) {
        if (_state != STATE_STT) return;
        _reqOk = resp.ok; _reqStatus = resp.status; _reqBody = resp.body; _reqError = resp.error; _reqDone = true;
    });
    if (_reqId == 0)
    {
        wipeBuffer();
        playClip(_offlineClip);
        finish(RESULT_OFFLINE);
    }
}

/// @brief The assistant service's answer: {"text": "...", "understood": true, "intent": {"kind": "mode", ...} | null,
///        "reply": "...", "speak": true}
void PanicButtonVoice::onAssistResponse()
{
    if (!_reqOk)
    {
        LOG_W(MODULE_PREFIX, "assist failed: %s %d %s%s", _reqError.c_str(), _reqStatus, _reqBody.substring(0, 120).c_str(),
                    (_reqStatus == 401 || _reqStatus == 403) ? " (the device key was rejected)" : "");
        playClip(_offlineClip);
        leds(R"("pattern":"Flash","params":{"c":"ff0000","n":2,"onMs":150,"offMs":150})");
        finish(RESULT_OFFLINE);
        return;
    }
    RaftJson resp(_reqBody);
    _heardText = resp.getString("text", "");
    _replyText = resp.getString("reply", "");
    bool understood = resp.getBool("understood", true);
    bool speak = resp.getBool("speak", true);
    String intentJson = resp.getString("intent", "");
    bool hasIntent = intentJson.startsWith("{");
    _replyMood = resp.getString("mood", "");
    if (hasIntent && RaftJson(intentJson).getString("kind", "").equals("mood"))
    {
        // "Be a grumpy waiter": the responder's mood is a HomeLink setting, sent with every request from now on
        String mood = RaftJson(intentJson).getString("mood", "");
        HomeLink* pHome = HomeLink::instance();
        if (pHome)
            pHome->setSetting("mood", mood.equals("butler") ? String("") : mood);
        LOG_I(MODULE_PREFIX, "mood now \"%s\"", mood.c_str());
    }
    LOG_I(MODULE_PREFIX, "assist heard: \"%s\"%s%s reply: \"%s\"", _heardText.c_str(), hasIntent ? " intent " : "",
                hasIntent ? intentJson.c_str() : "", _replyText.c_str());
    if (_heardText.length() == 0)
    {
        playClip(_nothingClip);
        leds(R"("rgb":"ff8000")");
        finish(RESULT_NOTHING_HEARD);
        return;
    }
    if (hasIntent)
    {
        // A command for the button itself: the mode engine acts on it; the reply (its name, usually) is spoken
        if (giveIntent(_heardText, intentJson))
            _lastResult = RESULT_MODE;
        else
        {
            understood = false;
            _replyText = "";
        }
    }
    else
    {
        // An answer or a tease: nothing for the mode engine to do, but it keeps the record of what was heard
        _lastResult = understood ? RESULT_ANSWER : RESULT_TEASE;
        giveIntent(_heardText, understood ? R"({"kind":"answer"})" : R"({"kind":"tease"})");
    }
    if (!understood)
    {
        playClip(_teaseClip);
        leds(R"("rgb":"ff8000")");
        setState(STATE_REPLY);
        return;
    }
    if (speak && _ttsEnable && _replyText.length())
    {
        sendAssistTts(_replyText, hasIntent);
        return;
    }
    playClip(_doneClip);
    leds(R"("rgb":"00ff00")");
    setState(STATE_REPLY);
}

/// @brief Where the spoken reply to a command is kept: <ttsCache>/<hash of mood, language and text>.wav, or "" when
///        there is no cache (no SD card). The replies to the button's own commands are a small fixed set ("Volume
///        six.", "Party mode."), so after the first time each plays at once instead of being fetched
String PanicButtonVoice::ttsCachePath(const String& mood, const String& text)
{
    if (!_ttsCache.length())
        return "";
    struct stat st;
    if ((stat(_ttsCache.c_str(), &st) != 0) && (mkdir(_ttsCache.c_str(), 0755) != 0))
        return "";
    String key = mood + "|" + _lang + "|" + text;
    uint32_t h = 2166136261u;                       // FNV-1a
    for (size_t i = 0; i < key.length(); i++)
        h = (h ^ (uint8_t)key[i]) * 16777619u;
    char name[16];
    snprintf(name, sizeof(name), "/%08lx.wav", (unsigned long)h);
    return _ttsCache + name;
}

/// @brief Speak text through the assistant service: GET <assistUrl>/tts?text=... returns a WAV. cacheable: the reply
///        to a command, played from the cache if it is there and kept there once fetched
void PanicButtonVoice::sendAssistTts(const String& text, bool cacheable)
{
    HomeLink* pHome = HomeLink::instance();
    String mood = _replyMood.length() ? _replyMood : pHome->getSetting("mood");
    _ttsPlayPath = _ttsFile;
    _ttsPartPath = "";
    String cached = cacheable ? ttsCachePath(mood.length() ? mood : String("butler"), text) : String("");
    if (cached.length())
    {
        struct stat st;
        if ((stat(cached.c_str(), &st) == 0) && (st.st_size > WAV_HEADER_LEN) && _pSynth && _pSynth->playClipPath(cached))
        {
            LOG_I(MODULE_PREFIX, "reply from the cache: %s", cached.c_str());
            leds(R"("rgb":"00ff00")");
            setState(STATE_REPLY);
            return;
        }
        _ttsPlayPath = cached;
        _ttsPartPath = cached + ".part";
    }
    HomeLink::Request req;
    req.path = pHome->assistUrl() + "/tts?lang=" + urlEncode(_lang) + "&text=" + urlEncode(text);
    if (mood.length())
        req.headers.push_back("X-Assist-Mood: " + mood);
    req.respFile = _ttsPartPath.length() ? _ttsPartPath : _ttsPlayPath;
    req.timeoutMs = 20000;
    pHome->assistAuth(req);
    setState(STATE_TTS_GET);
    _reqFileLen = 0;
    _reqId = pHome->request(std::move(req), [this](const HomeLink::Response& resp) {
        if (_state != STATE_TTS_GET) return;
        _reqOk = resp.ok; _reqStatus = resp.status; _reqError = resp.error; _reqFileLen = resp.fileLen; _reqDone = true;
    });
    if (_reqId == 0)
    {
        playClip(_sayOnly ? _offlineClip : _doneClip);
        setState(STATE_REPLY);
    }
}

/// @brief Hand an intent to the mode engine ({"voice": {"text": ..., "intent": {...}}}); true if it acted on it
bool PanicButtonVoice::giveIntent(const String& text, const String& intentJson)
{
    _lastIntent = RaftJson(intentJson).getString("kind", "?");
    String mode = RaftJson(intentJson).getString("mode", "");
    if (mode.length())
        _lastIntent += ":" + mode;
    if (!_pDeviceManager)
        return false;
    RaftDevice* pModes = _pDeviceManager->getDevice(_modesDevice);
    if (!pModes)
    {
        LOG_W(MODULE_PREFIX, "giveIntent: no device %s", _modesDevice.c_str());
        return false;
    }
    String cmd = String(R"({"voice":{"text":")") + Raft::escapeString(text.c_str(), true) + R"(","intent":)" + intentJson + "}}";
    RaftRetCode rc = pModes->sendCmdJSON(cmd.c_str());
    if (rc != RAFT_OK)
        LOG_W(MODULE_PREFIX, "giveIntent: %s didn't act on %s (%d)", _modesDevice.c_str(), intentJson.c_str(), (int)rc);
    return rc == RAFT_OK;
}

String PanicButtonVoice::urlEncode(const String& s)
{
    static const char* const HEX = "0123456789ABCDEF";
    String out;
    out.reserve(s.length() * 3 / 2);
    for (uint32_t i = 0; i < s.length(); i++)
    {
        uint8_t c = (uint8_t)s[i];
        if (isalnum(c) || (c == '-') || (c == '_') || (c == '.') || (c == '~'))
            out += (char)c;
        else
        {
            out += '%';
            out += HEX[c >> 4];
            out += HEX[c & 15];
        }
    }
    return out;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief The three Home Assistant requests
void PanicButtonVoice::sendStt()
{
    if (_assist)
    {
        sendAssist();
        return;
    }
    HomeLink* pHome = HomeLink::instance();
    uint32_t samples = _pcmSamples;
    writeWavHeader(samples);
    String provider = pHome->getSetting("stt", "");
    HomeLink::Request req;
    req.method = "POST";
    req.path = "/api/stt/" + (provider.length() ? provider : String("cloud"));
    req.contentType = "audio/wav";
    req.pBinBody = _pBuf;
    req.binLen = WAV_HEADER_LEN + samples * 2;
    req.headers.push_back("X-Speech-Content: format=wav; codec=pcm; sample_rate=" + String(_sampleRate) +
                "; bit_rate=16; channel=1; language=" + _lang);
    req.respMax = 2048;
    req.timeoutMs = 20000;
    leds(R"("pattern":"Beat","params":{"c":"0000ff","rateMs":400,"onMs":80})");
    setState(STATE_STT);
    LOG_I(MODULE_PREFIX, "stt: sending %u ms of audio to %s", (unsigned)(samples * 1000 / _sampleRate), req.path.c_str());
    _reqId = pHome->request(std::move(req), [this](const HomeLink::Response& resp) {
        if (_state != STATE_STT) return;
        _reqOk = resp.ok; _reqStatus = resp.status; _reqBody = resp.body; _reqError = resp.error; _reqDone = true;
    });
    if (_reqId == 0)
    {
        wipeBuffer();
        playClip(_offlineClip);
        finish(RESULT_OFFLINE);
    }
}

void PanicButtonVoice::sendConverse(const String& text)
{
    HomeLink* pHome = HomeLink::instance();
    HomeLink::Request req;
    req.method = "POST";
    req.path = "/api/conversation/process";
    String agent = pHome->getSetting("agent", "");
    req.body = String(R"({"text":")") + Raft::escapeString(text.c_str(), true) + R"(","language":")" + _lang + "\"" +
                (agent.length() ? (R"(,"agent_id":")" + agent + "\"") : String("")) + "}";
    req.respMax = 4096;
    req.timeoutMs = 15000;
    setState(STATE_CONVERSE);
    _reqId = pHome->request(std::move(req), [this](const HomeLink::Response& resp) {
        if (_state != STATE_CONVERSE) return;
        _reqOk = resp.ok; _reqStatus = resp.status; _reqBody = resp.body; _reqError = resp.error; _reqDone = true;
    });
    if (_reqId == 0)
    {
        playClip(_offlineClip);
        finish(RESULT_OFFLINE);
    }
}

void PanicButtonVoice::sendTtsUrl(const String& text)
{
    HomeLink* pHome = HomeLink::instance();
    HomeLink::Request req;
    req.method = "POST";
    req.path = "/api/tts_get_url";
    req.body = String(R"({"engine_id":")") + pHome->getSetting("tts", "") + R"(","message":")" + Raft::escapeString(text.c_str(), true) +
                R"(","language":")" + _lang + R"(","options":{"preferred_format":"wav","preferred_sample_rate":16000,"preferred_sample_channels":1,"preferred_sample_bytes":2}})";
    req.respMax = 1024;
    req.timeoutMs = 15000;
    _reqDone = false;
    _reqId = pHome->request(std::move(req), [this](const HomeLink::Response& resp) {
        if (_state != STATE_TTS_URL) return;
        _reqOk = resp.ok; _reqStatus = resp.status; _reqBody = resp.body; _reqError = resp.error; _reqDone = true;
    });
    if (_reqId == 0)
    {
        playClip(_doneClip);
        setState(STATE_REPLY);
    }
}

void PanicButtonVoice::sendTtsGet(const String& path)
{
    HomeLink* pHome = HomeLink::instance();
    HomeLink::Request req;
    req.path = path;                // relative to the HA URL (the proxy path), or a full URL
    req.respFile = _ttsFile;
    _ttsPlayPath = _ttsFile;
    _ttsPartPath = "";
    req.timeoutMs = 15000;
    req.noAuth = path.startsWith("http");
    setState(STATE_TTS_GET);
    _reqFileLen = 0;
    _reqId = pHome->request(std::move(req), [this](const HomeLink::Response& resp) {
        if (_state != STATE_TTS_GET) return;
        _reqOk = resp.ok; _reqStatus = resp.status; _reqError = resp.error; _reqFileLen = resp.fileLen; _reqDone = true;
    });
    if (_reqId == 0)
    {
        playClip(_doneClip);
        setState(STATE_REPLY);
    }
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Helpers: clips and the words
bool PanicButtonVoice::playClip(const String& name)
{
    findDevices();
    if (!_pSynth || (name.length() == 0))
        return false;
    return _pSynth->playClip(name);
}

bool PanicButtonVoice::clipPlaying() const
{
    return _pSynth && _pSynth->isClipPlaying();
}

void PanicButtonVoice::leds(const char* pJsonBody)
{
    findDevices();
    if (!_pLeds)
        return;
    String cmd = String(R"({"seg":")") + _ledsSeg + "\"," + pJsonBody + "}";
    _pLeds->sendCmdJSON(cmd.c_str());
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Commands
RaftRetCode PanicButtonVoice::sendCmdBinary(uint32_t formatCode, const uint8_t* pData, uint32_t dataLen)
{
    if (!pData || (dataLen == 0))
        return RAFT_INVALID_DATA;
    switch (pData[0])
    {
        case CMD_ASK:
            return ask() ? RAFT_OK : RAFT_BUSY;
        case CMD_CANCEL:
            cancel();
            return RAFT_OK;
        case CMD_TEASE_PCT:
            if (dataLen < 2) return RAFT_INVALID_DATA;
            _teasePct = std::min<uint8_t>(pData[1], 100);
            return RAFT_OK;
        default:
            return RAFT_INVALID_OPERATION;
    }
}

RaftRetCode PanicButtonVoice::sendCmdJSON(const char* jsonCmd)
{
    if (!jsonCmd)
        return RAFT_INVALID_DATA;
    RaftJson cmd(jsonCmd, false);
    if (cmd.getBool("ask", false))
    {
        _wakeAsk = cmd.getBool("wake", false);
        return ask() ? RAFT_OK : RAFT_BUSY;
    }
    if (cmd.getBool("cancel", false))
    {
        cancel();
        return RAFT_OK;
    }
    String text = cmd.getString("say", "");
    if (text.length())
        return say(text) ? RAFT_OK : RAFT_BUSY;
    String file = cmd.getString("sendFile", "");
    if (file.length())
        return askFile(file) ? RAFT_OK : RAFT_BUSY;
    String rec = cmd.getString("recordFile", "");
    if (rec.length())
        return recordFile(rec, (uint32_t)(cmd.getDouble("seconds", 8) * 1000)) ? RAFT_OK : RAFT_BUSY;
    // The mode engine keeps us told of its sub-mode names and the current one (for the assistant service's grammar)
    if (cmd.contains("modes") || cmd.contains("mode"))
    {
        _modeNames = cmd.getString("modes", _modeNames.c_str());
        _modeNow = cmd.getString("mode", _modeNow.c_str());
        return RAFT_OK;
    }
    return RAFT_INVALID_DATA;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Named values: busy, state, listening, level, result
double PanicButtonVoice::getNamedValue(const char* pParam, bool& isFresh) const
{
    isFresh = true;
    if (strcasecmp(pParam, "busy") == 0) return _state != STATE_IDLE;
    if (strcasecmp(pParam, "state") == 0) return _state;
    if (strcasecmp(pParam, "listening") == 0) return _state == STATE_CAPTURE;
    if (strcasecmp(pParam, "level") == 0) return _capLevel;
    if (strcasecmp(pParam, "result") == 0) return _lastResult;
    isFresh = false;
    return 0;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Status: state, busy, listening, result, level (<H), requests (B)
void PanicButtonVoice::formStatus(std::vector<uint8_t>& status) const
{
    status.clear();
    status.reserve(STATUS_LEN);
    status.push_back(_state);
    status.push_back(_state != STATE_IDLE ? 1 : 0);
    status.push_back(_state == STATE_CAPTURE ? 1 : 0);
    status.push_back(_lastResult);
    uint16_t level = (_state == STATE_CAPTURE) ? _capLevel : 0;
    status.push_back(level & 0xff);
    status.push_back(level >> 8);
    status.push_back((uint8_t)std::min<uint32_t>(_requestCount, 255));
}

String PanicButtonVoice::getStatusJSON() const
{
    std::vector<uint8_t> data;
    uint16_t timeVal = (uint16_t)(_statusChangeMs & 0xFFFF);
    data.push_back(timeVal >> 8);
    data.push_back(timeVal & 0xff);
    data.insert(data.end(), _status.begin(), _status.end());
    return "{\"" + String(getDeviceID().getAddress()) + "\":{\"x\":\"" + Raft::getHexStr(data.data(), data.size()) +
            "\",\"_i\":\"" + String(getDeviceTypeIndex()) + "\"}}";
}

std::vector<uint8_t> PanicButtonVoice::getStatusBinary() const
{
    std::vector<uint8_t> data;
    uint16_t timeVal = (uint16_t)(_statusChangeMs & 0xFFFF);
    data.push_back(timeVal >> 8);
    data.push_back(timeVal & 0xff);
    data.insert(data.end(), _status.begin(), _status.end());
    std::vector<uint8_t> binBuf;
    genBinaryDataMsg(binBuf, getDeviceTypeIndex(), _pBuf ? DeviceOnlineState::ONLINE : DeviceOnlineState::OFFLINE, 0, data);
    return binBuf;
}

String PanicButtonVoice::getDebugJSON(bool includeBraces) const
{
    char buf[300];
    snprintf(buf, sizeof(buf), R"("state":%d,"result":%d,"reqs":%u,"samples":%u,"level":%u,"floor":%u,"peak":%u,"buf":%d,"mic":%d,"synth":%d,"leds":%d,"teasePct":%d)",
                _state, _lastResult, (unsigned)_requestCount, (unsigned)_pcmSamples, (unsigned)_capLevel, (unsigned)_capFloor, (unsigned)_capPeak,
                _pBuf != nullptr, _pMic != nullptr, _pSynth != nullptr, _pLeds != nullptr, _teasePct);
    String json = String(buf) + R"(,"heard":")" + Raft::escapeString(_heardText.c_str(), true) + R"(","reply":")" +
                Raft::escapeString(_replyText.c_str(), true) + R"(","intent":")" + Raft::escapeString(_lastIntent.c_str(), true) +
                R"(","assist":)" + String(_assist ? 1 : 0);
    return includeBraces ? "{" + json + "}" : json;
}

uint32_t PanicButtonVoice::getDeviceInfoTimestampMs(bool includeElemOnlineStatusChanges, bool includePollDataUpdates) const
{
    return _statusChangeMs;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Device type record
bool PanicButtonVoice::getDeviceTypeRecord(DeviceTypeRecordDynamic& devTypeRec) const
{
    char infoJson[1600];
    snprintf(infoJson, sizeof(infoJson),
        R"~({"name":"PanicButton Voice","desc":"Press-to-talk voice assist through the assistant service or Home Assistant","manu":"Rob Dobson","type":"PanicButtonVoice","clas":["VOICE"],)~"
        R"~("resp":{"b":%u,"a":[)~"
            R"~({"n":"state","t":"B","r":[0,9],"f":"d","o":"uint8","desc":"0 idle, 1 prompt, 2 mic handover, 3 listening, 4 speech to text, 5 thinking, 6-7 fetching the reply, 8 replying"},)~"
            R"~({"n":"busy","t":"B","r":[0,1],"f":"b","o":"bool"},)~"
            R"~({"n":"listening","t":"B","r":[0,1],"f":"b","o":"bool","desc":"The microphone is being recorded"},)~"
            R"~({"n":"result","t":"B","r":[0,8],"f":"d","o":"uint8","desc":"Last request: 0 none, 1 done, 2 answered, 3 teased, 4 offline, 5 cancelled, 6 error, 7 nothing heard, 8 a command for the button, done"},)~"
            R"~({"n":"level","t":"<H","r":[0,32767],"f":"d","o":"uint16","vs":false,"desc":"Sound level while listening"},)~"
            R"~({"n":"requests","t":"B","r":[0,255],"f":"d","o":"uint8","vs":false})~"
        R"~(]},)~"
        R"~("actions":[)~"
            R"~({"n":"ask","w":"01","desc":"Your wish is my command: listen for a request"},)~"
            R"~({"n":"cancel","w":"02","desc":"Cancel the request"},)~"
            R"~({"n":"teasePct","t":"B","w":"03","r":[0,100],"d":%u,"desc":"How often to tease instead of doing it (%%)"})~"
        R"~(]})~",
        (unsigned)STATUS_LEN, (unsigned)_teasePct);
    devTypeRec = DeviceTypeRecordDynamic(getConfiguredDeviceType().c_str(), "", "", "", "", STATUS_LEN, infoJson, nullptr);
    return true;
}
