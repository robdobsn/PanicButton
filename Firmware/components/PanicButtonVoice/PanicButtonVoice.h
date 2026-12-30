////////////////////////////////////////////////////////////////////////////////
//
// PanicButtonVoice.h
//
// Press-to-talk voice assist as a Raft device (static, "class": "PanicButtonVoice"),
// compiled only into builds that define PANICBUTTON_VOICE (the Lucy Panic Button).
//
// A request: play the prompt clip ("your wish is my command"; the "ding"
// earcon instead when the wake word started it, {"ask":1,"wake":1} from
// PanicButtonModes), take the microphone over from PanicButtonMic, record up to
// maxCaptureMs of 16 kHz PCM (stopping after silenceMs of quiet once speech
// has been heard), then one of two backends (2026-12-05), chosen by HomeLink's
// settings:
//
// - The assistant service (assistUrl set; Cloud/assist in the repo): one POST of
//   the WAV to <assistUrl>/assist returns the text heard, an intent when the
//   words were a command for the button itself (a mode change, "next", "party
//   on", the dice...) and a short reply. The intent goes to the mode engine
//   (the modes device's {"voice": ...} command), the reply is spoken through
//   <assistUrl>/tts (a WAV, downloaded and played as a clip). No home
//   automation system is needed.
// - Home Assistant (no assistUrl): HA's speech-to-text, its conversation
//   agent, then HA's text-to-speech, as before.
//
// Either way the fixed replies are clips: "done", the tease clip when the
// request could not be acted on (or, with teasePct, now and then anyway),
// "pardon" when nothing was heard, "can't reach the house" when offline.
//
// PRIVACY: this is the one component that sends microphone audio off the
// device. It does so only for one request at a time after the owner has
// pressed the button and heard the prompt, only to the configured assistant
// service or Home Assistant URL, with the words lit red for the whole capture.
// A recognised command for the button is acted on from the text and goes no
// further. The audio lives
// in one PSRAM buffer that is wiped as soon as the request has been sent or
// cancelled; no audio is published, logged or reachable over REST, and nothing
// is written to the file system except by the one explicit command for it:
// {"recordFile": path, "seconds": n} (2026-12-07) writes the microphone raw to
// a WAV in the file system for the wake word training (the PC plays known
// audio at the button and fetches what it heard), sends nothing and is never
// triggered by the device itself. PanicButtonMic itself keeps its rule (no sample
// path at all): it is suspended for the capture and resumed after it. Any
// change to this component should be reviewed with that in mind.
//
// Plan: devdocs/panic-button-plan.md section 6
//
////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <vector>
#include "RaftDevice.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/i2s_pdm.h"

class PanicButtonMic;
class PanicButtonSynth;
class HomeLink;

class PanicButtonVoice : public RaftDevice
{
public:
    PanicButtonVoice(const char* pDeviceClassName, const char* pConfigStr);
    virtual ~PanicButtonVoice();

    static RaftDevice* create(const char* pClassName, const char* pDevConfigJson)
    {
        return new PanicButtonVoice(pClassName, pDevConfigJson);
    }

    // RaftDevice overrides
    virtual void setup() override;
    virtual void loop() override;
    virtual String getStatusJSON() const override;
    virtual std::vector<uint8_t> getStatusBinary() const override;
    virtual String getDebugJSON(bool includeBraces) const override;
    virtual uint32_t getDeviceInfoTimestampMs(bool includeElemOnlineStatusChanges, bool includePollDataUpdates) const override;
    virtual bool getDeviceTypeRecord(DeviceTypeRecordDynamic& devTypeRec) const override;
    virtual String getConfiguredDeviceType() const override { return "PanicButtonVoice"; }
    virtual RaftRetCode sendCmdBinary(uint32_t formatCode, const uint8_t* pData, uint32_t dataLen) override;
    virtual RaftRetCode sendCmdJSON(const char* jsonCmd) override;
    virtual double getNamedValue(const char* pParam, bool& isFresh) const override;

    // Commands (actions)
    static constexpr uint8_t CMD_ASK = 0x01;        // start a request
    static constexpr uint8_t CMD_CANCEL = 0x02;     // cancel the request in progress
    static constexpr uint8_t CMD_TEASE_PCT = 0x03;  // % of requests teased instead of done

    // C++ API (main task)
    bool ask();
    bool askFile(const String& path);   // as ask(), but with a 16 kHz 16-bit mono PCM WAV from the file system
                                        // instead of the microphone (testing the backend without speaking)
    bool say(const String& text);       // speak text through the backend's TTS (no capture)
    bool recordFile(const String& path, uint32_t ms);   // the microphone raw to a WAV file for up to maxCaptureMs: the
                                        // wake word work's way of hearing what the button hears (nothing is sent)
    void cancel();
    bool isBusy() const { return _state != STATE_IDLE; }

    enum State : uint8_t
    {
        STATE_IDLE = 0,
        STATE_PROMPT,       // the prompt clip
        STATE_MIC_HANDOVER, // waiting for PanicButtonMic to release the microphone
        STATE_CAPTURE,      // recording
        STATE_STT,          // speech to text request
        STATE_CONVERSE,     // conversation request
        STATE_TTS_URL,      // asking for the spoken reply
        STATE_TTS_GET,      // downloading it
        STATE_REPLY,        // playing the reply
        STATE_FINISH
    };
    enum Result : uint8_t
    {
        RESULT_NONE = 0, RESULT_DONE, RESULT_ANSWER, RESULT_TEASE, RESULT_OFFLINE, RESULT_CANCELLED, RESULT_ERROR, RESULT_NOTHING_HEARD,
        RESULT_MODE         // a command for the button itself, done on the device
    };

private:
    // Config
    String _micDevice = "mic";
    String _synthDevice = "synth";
    String _ledsDevice = "leds";
    String _ledsSeg = "words";
    int _clkPin = 13;
    int _dataPin = 12;
    int _i2sPort = 0;
    bool _rightSlot = false;
    bool _dsr16 = true;
    uint32_t _sampleRate = 16000;
    uint32_t _maxCaptureMs = 8000;
    uint32_t _silenceMs = 700;
    uint32_t _minSpeechMs = 300;
    float _startRatio = 3.0f;           // speech when the level is this many times the noise floor
    float _endRatio = 1.5f;
    uint32_t _floorMs = 320;            // the noise floor is measured over this long at the start
    uint32_t _floorMin = 4;             // the floor is never taken as quieter than this many counts RMS (the mic's
                                        // PCM is small: a quiet room is 1-3 counts, speech across a desk 15-60)
    uint32_t _gainTarget = 12000;       // the recording is scaled so its loudest block RMS reaches about this
    float _gainMax = 60.0f;             // ... by at most this factor (36 dB)
    String _promptClip = "wish";
    String _wakeClip = "ding";          // the earcon after the wake word, in place of the spoken prompt
    bool _wakeAsk = false;              // this request came from the wake word
    String _recordPath;                 // recordFile(): where the raw capture goes, "" otherwise
    uint32_t _recordMs = 0;
    String _teaseClip = "tease";
    String _doneClip = "done";
    String _offlineClip = "cantreach";
    String _nothingClip = "pardon";
    uint8_t _teasePct = 0;
    String _lang = "en-GB";
    bool _ttsEnable = true;
    String _ttsFile = "/local/tts.wav";
    String _ttsCache = "/sd/ttscache";  // spoken replies to the button's own commands, kept to play again ("" none)
    String _ttsPlayPath;                // the reply being fetched: where it will be played from
    String _ttsPartPath;                // ... and where it is downloaded first, when that is a cache entry
    uint32_t _trimMs = 300;             // a recording keeps this much either side of the speech (0: all of it)
    uint32_t _pubMs = 200;
    String _modesDevice = "modes";      // the mode engine, which gets the intents

    // Other devices
    PanicButtonMic* _pMic = nullptr;
    PanicButtonSynth* _pSynth = nullptr;
    RaftDevice* _pLeds = nullptr;
    void findDevices();

    // The request
    State _state = STATE_IDLE;
    Result _lastResult = RESULT_NONE;
    uint32_t _stateStartMs = 0;
    bool _sayOnly = false;              // say(): skip the prompt and capture
    String _sayText;
    String _heardText;
    String _replyText;
    String _lastIntent;                 // what the assistant service made of it (mode:party, next, ...; "" none)
    bool _assist = false;               // this request uses the assistant service rather than HA
    String _modeNames;                  // the mode engine's sub-mode names (comma separated) and the current one,
    String _modeNow;                    // sent to the assistant service for its grammar
    String _replyMood;                  // the mood the service answered in (its "mood"), sent back for the reply's voice
    uint32_t _requestCount = 0;
    uint32_t _reqId = 0;
    bool _reqDone = false;
    bool _reqOk = false;
    int _reqStatus = 0;
    String _reqBody;
    String _reqError;
    uint32_t _reqFileLen = 0;
    void setState(State state);
    void finish(Result result);
    void startCapture();
    void sendStt();
    void sendConverse(const String& text);
    void sendTtsUrl(const String& text);
    void sendTtsGet(const String& path);
    void warmAssist();
    void sendAssist();
    void onAssistResponse();
    void sendAssistTts(const String& text, bool cacheable = false);
    String ttsCachePath(const String& mood, const String& text);
    bool giveIntent(const String& text, const String& intentJson);
    static String urlEncode(const String& s);
    bool playClip(const String& name);
    void leds(const char* pJsonBody);
    bool clipPlaying() const;

    // Audio buffer: a WAV header then PCM, in PSRAM; wiped after use
    uint8_t* _pBuf = nullptr;
    uint32_t _bufCapSamples = 0;
    static constexpr uint32_t WAV_HEADER_LEN = 44;
    volatile uint32_t _pcmSamples = 0;
    void wipeBuffer();
    void writeWavHeader(uint32_t numSamples);

    // Capture task (owns the PDM channel for one request)
    TaskHandle_t _capTask = nullptr;
    volatile bool _capStop = false;
    volatile bool _capDone = false;
    volatile bool _capSpeechHeard = false;
    volatile uint16_t _capLevel = 0;    // latest block RMS
    volatile uint32_t _capFloor = 0;
    volatile uint32_t _capPeak = 0;     // loudest block of the last capture (after the DC blocker)
    volatile int _capError = 0;
    i2s_chan_handle_t _rxChan = nullptr;
    static void captureEntry(void* pArg);
    void captureLoop();

    // Published status
    std::vector<uint8_t> _status;
    uint32_t _statusChangeMs = 0;
    uint32_t _lastStatusCheckMs = 0;
    void formStatus(std::vector<uint8_t>& status) const;
    static constexpr uint32_t STATUS_LEN = 7;

    static constexpr const char* MODULE_PREFIX = "PanicButtonVoice";
};
