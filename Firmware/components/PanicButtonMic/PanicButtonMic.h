////////////////////////////////////////////////////////////////////////////////
//
// PanicButtonMic.h
//
// The PanicButton's microphone as a Raft device (static, created from
// DevMan.Devices with "class": "PanicButtonMic"): the sound level (LevelMeter)
// and the "Lucy Panic" wake word detector.
//
// PRIVACY (non-negotiable): no audio ever leaves the device, through any route
// (attributes, actions, REST, MicroPython, debug JSON or logs). Samples exist
// only in the capture task's read buffer, and
// in the wake word detector's one FFT frame, and are wiped when capture stops;
// the detector keeps 1.6 s of log-mel features (no samples) for its window.
// Only derived values are published: levels (at no more than 10 Hz) and the wake word's score and
// detection count. The "wakeTest" command feeds the detector a WAV the owner
// uploaded, never the microphone, and reports scores only.
// Any change to this device should be reviewed for this.
//
// The wake word (LucyPanic build, plan section 6.6): WakeWord.cpp runs on the
// same blocks the level meter gets, on its own low-priority task; the model is a
// file ("wakeModel", /local/wake/lucy_panic.kws) loaded a few seconds after
// boot and on "wakeReload". Settings "wake" and "wakeSens" are saved in NVS.
//
// Hardware: a TDK MMICT5837 PDM mic (CLK GPIO13, DATA GPIO12, left channel) on
// I2S0 in PDM RX mode at 16 kHz; the ESP32-S3 converts PDM to PCM in hardware.
// I2S1 is the synth's.
//
// Threads: a capture task (core 0, below the synth's render task) owns I2S0
// and the level meter. loop() (main task) only exchanges settings and a snapshot
// of the results with it under a lock, and publishes.
//
// Its data can be subscribed to like a bus device's (scripts:
// device.on_data("mic", ...)).
//
////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <vector>
#include "RaftDevice.h"
#include "RaftJsonNVS.h"
#include "LevelMeter.h"
#include "WakeWord.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/i2s_pdm.h"

class PanicButtonMic : public RaftDevice
{
public:
    PanicButtonMic(const char* pDeviceClassName, const char* pConfigStr);
    virtual ~PanicButtonMic();

    // Create function (for the device factory)
    static RaftDevice* create(const char* pClassName, const char* pDevConfigJson)
    {
        return new PanicButtonMic(pClassName, pDevConfigJson);
    }

    // RaftDevice overrides
    virtual void setup() override;
    virtual void loop() override;
    virtual String getStatusJSON() const override;
    virtual std::vector<uint8_t> getStatusBinary() const override;
    virtual String getDebugJSON(bool includeBraces) const override;
    virtual uint32_t getDeviceInfoTimestampMs(bool includeElemOnlineStatusChanges, bool includePollDataUpdates) const override;
    virtual bool getDeviceTypeRecord(DeviceTypeRecordDynamic& devTypeRec) const override;
    virtual String getConfiguredDeviceType() const override { return "PanicButtonMic"; }
    virtual RaftRetCode sendCmdBinary(uint32_t formatCode, const uint8_t* pData, uint32_t dataLen) override;
    virtual RaftRetCode sendCmdJSON(const char* jsonCmd) override;
    virtual double getNamedValue(const char* pParam, bool& isFresh) const override;
    virtual void registerForDeviceData(RaftDeviceDataChangeCB dataChangeCB, uint32_t minTimeBetweenReportsMs,
                const void* pCallbackInfo) override;

    // Hand the microphone over (C++ only, not an action): capture stops and I2S0 is released until resume().
    // Used by PanicButtonVoice for one voice request at a time; this device itself never touches the samples
    void suspend();
    void resume();
    bool isSuspended() const { return _suspended && !_snap.running; }

    // Command opcodes (first byte of a binary command = an action's "w")
    static constexpr uint8_t CMD_RATE = 0x01;               // report interval ms (uint16 LE, 100-10000)
    static constexpr uint8_t CMD_CAL_OFFSET = 0x04;         // K in 0.1 dB (uint16 LE): dB SPL = dBFS + K
    static constexpr uint8_t CMD_ENABLE = 0x05;             // 0 = mic off (I2S0 stopped), 1 = on
    static constexpr uint8_t CMD_WAKE = 0x06;               // 0 = wake word detection off, 1 = on
    static constexpr uint8_t CMD_WAKE_SENS = 0x07;          // wake word sensitivity 0-100 (uint8)

    static constexpr uint32_t MIN_RATE_MS = 100;            // readings go out at no more than 10 Hz

private:
    // Config (SysTypes entry)
    int _clkPin = 13;
    int _dataPin = 12;
    int _i2sPort = 0;
    uint32_t _sampleRate = 16000;
    bool _rightSlot = false;            // the mic's channel (SELECT pin): false = left
    bool _clkInvert = false;
    bool _dsr16 = true;                 // PDM clock 128 x the sample rate (2.048 MHz at 16 kHz), else 64 x
    int _taskCore = 0;
    int _taskPriority = 5;
    uint32_t _taskStack = 6144;       // the 1 KB read buffer, the meter and logging on start/stop
    uint32_t _dmaDescs = 6;
    uint32_t _dmaFrames = 256;
    uint32_t _readSamples = 256;
    float _sensDbfs = -37.0f;           // mic sensitivity at 94 dB SPL (dBFS), for the default K
    float _pcmGainDb = 0.0f;            // gain of the S3's PDM to PCM conversion, for the default K
    String _synthDevice = "synth";
    uint32_t _spkIdleMs = 200;          // the synth counts as sounding when its idleMs is below this
    uint32_t _spkCheckMs = 50;

    // Settings (actions; saved in NVS)
    struct Settings
    {
        bool enable = true;
        uint32_t rateMs = 250;
        uint16_t calOffsetX10 = 1310;   // K in 0.1 dB
        bool calSet = false;            // K set by the calOffset action (status cal-valid), at this PDM clock
        bool wake = false;              // the wake word detector runs (when its model is loaded)
        uint8_t wakeSens = 50;          // 0-100, 50 = the model's own threshold
    };
    Settings _settings;
    uint16_t _defaultCalOffsetX10 = 1310;
    RaftJsonNVS _savedSettings{"panicmic"};
    void loadSettings();
    void saveSettings();
    void applySettings();               // hand the settings to the capture task
    bool _suspended = false;            // the microphone is lent out (PanicButtonVoice)
    bool _standby = false;              // the power device's standby: capture stops (not the same as lent out)
    uint32_t _lastStandbyCheckMs = 0;
    String _powerDevice = "power";
    uint32_t pdmClockHz() const { return _sampleRate * 64 * (_dsr16 ? 2 : 1); }

    // Results from the capture task (no audio)
    struct Snapshot
    {
        panicbuttonmic::LevelMeter::Report rep;
        bool running = false;
        bool overload = false;          // I2S receive overruns during the report's window
        uint16_t loadPermille = 0;
        uint32_t maxProcUs = 0;
        uint32_t overruns = 0;
        uint32_t readErrors = 0;
        int32_t startErr = 0;
        uint32_t startFails = 0;
        // The wake word detector (plan 6.6): only its score and count come out of the task
        bool wakeRunning = false;
        uint32_t wakeCount = 0;
        uint32_t wakeMs = 0;
        uint16_t wakeScoreX1000 = 0;
        uint32_t wakeInferUs = 0;
        uint32_t wakeMaxUs = 0;
    };

    // Shared with the capture task, under _lock
    mutable portMUX_TYPE _lock = portMUX_INITIALIZER_UNLOCKED;
    Settings _sharedSettings;
    uint32_t _settingsGen = 0;
    panicbuttonmic::WakeWord* _pWakeShared = nullptr;   // the detector the task feeds (nullptr: none)
    volatile uint32_t _taskSettingsGenSeen = 0;
    Snapshot _sharedSnap;
    uint32_t _snapGen = 0;

    // Capture task (its own state: touched only by the task)
    TaskHandle_t _taskHandle = nullptr;
    volatile bool _taskStop = false;
    volatile bool _taskExited = false;
    panicbuttonmic::LevelMeter _meter;

    // Wake word (main task owns the detector; the task gets a pointer under _lock). The model is a file in
    // LittleFS loaded once the file system is up; its buffers are in PSRAM
    String _wakeModelPath = "/local/wake/lucy_panic.kws";
    uint32_t _wakeHoldoffFrames = 32;    // no detection for this many frames (16 ms) after the speaker stops
    panicbuttonmic::WakeWord* _pWake = nullptr;
    String _wakeLoadErr;
    uint32_t _wakeLoadTries = 0;
    uint32_t _wakeLoadRetryMs = 0;
    bool _wakeReloadWanted = false;
    volatile bool _spkShared = false;
    void loadWake();
    void unloadWake();
    void shareWake(panicbuttonmic::WakeWord* pWake);
    static void* psramAlloc(size_t size);
    static void psramFree(void* p);
    static uint32_t clockUs();
    // The model runs on its own low-priority task (core 1) so the capture task never waits for it
    TaskHandle_t _inferTaskHandle = nullptr;
    panicbuttonmic::WakeWord* volatile _pWakeInfer = nullptr;
    volatile bool _inferBusy = false;
    volatile bool _inferTaskStop = false;
    portMUX_TYPE _wakeLock = portMUX_INITIALIZER_UNLOCKED;
    static void inferTaskEntry(void* pArg);
    void inferTaskLoop();
    static void wakeLock(void* pArg) { portENTER_CRITICAL(&((PanicButtonMic*)pArg)->_wakeLock); }
    static void wakeUnlock(void* pArg) { portEXIT_CRITICAL(&((PanicButtonMic*)pArg)->_wakeLock); }
    // A test: a WAV file through a fresh detector on its own task; the scores go to a JSON file
    String _wakeTestFile;
    String _wakeTestResult;
    volatile bool _wakeTestBusy = false;
    static void wakeTestEntry(void* pArg);
    void wakeTestTask();
    i2s_chan_handle_t _rxChan = nullptr;
    volatile uint32_t _overruns = 0;
    static void taskEntry(void* pArg);
    void taskLoop();
    bool startCapture(Snapshot& snap);
    void stopCapture();
    static bool onRecvQueueOverflow(i2s_chan_handle_t handle, i2s_event_data_t* pEvent, void* pUserCtx);

    // Main task copy of the results
    Snapshot _snap;
    uint32_t _lastSnapGen = 0;
    bool _spk = false;
    uint32_t _lastSpkCheckMs = 0;
    bool _haveReadings = false;

    // Published status
    std::vector<uint8_t> _status;
    uint32_t _statusChangeMs = 0;
    bool _pendingPublish = false;

    // Subscriber (DeviceManager's dispatcher)
    RaftDeviceDataChangeCB _dataChangeCB = nullptr;
    const void* _pDataChangeCBInfo = nullptr;

    // Helpers
    void checkSpeaker(uint32_t nowMs);
    double namedValue(const String& device, const char* pParam, bool& isValid) const;
    uint8_t statusBits() const;
    void formStatus(std::vector<uint8_t>& status) const;
    void publish(uint32_t nowMs);
    // Status layout: seq (B), status bits (B), level, rms, peak (<h, 0.1 dB), clipCount (B)
    static constexpr uint32_t STATUS_LEN = 9;
    static constexpr uint8_t STATUS_CLIP = 0x01;        // clipped samples in the interval
    static constexpr uint8_t STATUS_CAL_VALID = 0x02;   // a calibration offset has been set
    static constexpr uint8_t STATUS_RUNNING = 0x04;     // capture running
    static constexpr uint8_t STATUS_OVERLOAD = 0x08;    // audio lost to I2S receive overruns
    static constexpr uint8_t STATUS_SPK = 0x10;         // the synth is sounding

    static constexpr const char* MODULE_PREFIX = "PanicButtonMic";
};
