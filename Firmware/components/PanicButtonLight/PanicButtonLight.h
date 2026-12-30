////////////////////////////////////////////////////////////////////////////////
//
// PanicButtonLight.h
//
// The PanicButton's IR proximity sensors and ambient light as a Raft device (static,
// created from DevMan.Devices with "class": "PanicButtonLight"). The PanicButton is held
// like a game controller: fingers over IR1 and IR2 (underside, rear) work as
// analog triggers, the thumb over IR3 (top, centre) as a button.
//
// Readings come from the analog scanner (PanicButtonAnalog), which owns the
// multiplexer, ADC and emitters: per channel, reflected IR = lit - dark.
// This device smooths them, normalises them to 0-100 and turns them into
// pressed / released with hysteresis.
//
// Each sensor sees a large reading with no finger near (on v0.1 about 1500-
// 1700 mV, emitter light reaching the receiver directly); a finger adds about
// 1100-1300 mV more. So 0 is each sensor's learned no-finger level (it follows a
// drop at once, a rise slowly and not while pressed) and 100 is that plus the
// span: the calibrated one, or defaultSpanMv.
//
// A channel can work the other way up (fallsWhenPressed): IR3 with a wall
// between its emitter and receiver reads about 2500 mV with the thumb button
// up and 500-1300 mV pressed, as the disc moves below where the two views
// overlap. Its no-press level then follows a rise at once and a fall slowly,
// and prox counts the fall from it.
//
// A channel the analog scanner has off (irChannels in its config; IR1 and IR2
// in the Panic Button enclosure, which covers them) reads 0 and is never pressed.
//
// Its data can be subscribed to like a bus device's (scripts:
// device.on_data("light", ...)).
//
////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <vector>
#include "RaftDevice.h"
#include "RaftJsonNVS.h"

class PanicButtonLight : public RaftDevice
{
public:
    PanicButtonLight(const char* pDeviceClassName, const char* pConfigStr);
    virtual ~PanicButtonLight();

    // Create function (for the device factory)
    static RaftDevice* create(const char* pClassName, const char* pDevConfigJson)
    {
        return new PanicButtonLight(pClassName, pDevConfigJson);
    }

    // RaftDevice overrides
    virtual void setup() override;
    virtual void loop() override;
    virtual String getStatusJSON() const override;
    virtual std::vector<uint8_t> getStatusBinary() const override;
    virtual String getDebugJSON(bool includeBraces) const override;
    virtual uint32_t getDeviceInfoTimestampMs(bool includeElemOnlineStatusChanges, bool includePollDataUpdates) const override;
    virtual bool getDeviceTypeRecord(DeviceTypeRecordDynamic& devTypeRec) const override;
    virtual String getConfiguredDeviceType() const override { return "PanicButtonLight"; }
    virtual RaftRetCode sendCmdBinary(uint32_t formatCode, const uint8_t* pData, uint32_t dataLen) override;
    virtual double getNamedValue(const char* pParam, bool& isFresh) const override;
    virtual void registerForDeviceData(RaftDeviceDataChangeCB dataChangeCB, uint32_t minTimeBetweenReportsMs,
                const void* pCallbackInfo) override;

    // Command opcodes (first byte of a binary command = an action's "w")
    static constexpr uint8_t CMD_PRESS_THRESH = 0x01;       // % (0-100)
    static constexpr uint8_t CMD_RELEASE_THRESH = 0x02;     // % (0-100)
    static constexpr uint8_t CMD_AUTO_RANGE = 0x03;         // - start calibrating (track each channel's range)
    static constexpr uint8_t CMD_LOCK_RANGE = 0x04;         // - stop calibrating and save the ranges
    static constexpr uint8_t CMD_CLEAR_RANGE = 0x05;        // - back to the default ranges
    static constexpr uint8_t CMD_RATE = 0x06;               // report interval ms (uint16 LE)
    static constexpr uint8_t CMD_EMITTER_DUTY = 0x07;       // sensor (1-3), duty % (1-100): emitter brightness while pulsed
    static constexpr uint8_t CMD_PRESS_THRESH_CH = 0x08;    // sensor (1-3), % (0-100): one sensor's press threshold
    static constexpr uint8_t CMD_RELEASE_THRESH_CH = 0x09;  // sensor (1-3), % (0-100): one sensor's release threshold

    static constexpr uint32_t NUM_IR = 3;

private:
    // Config
    uint32_t _pubMs = 50;               // shortest report interval (a press or release is reported at once)
    uint16_t _irDeltaMv = 20;           // an IR or background change smaller than this isn't reported...
    uint32_t _keepAliveMs = 1000;       // ...unless nothing has been reported for this long
    float _smoothing = 0.5f;            // IIR weight of the newest reading (1 = none) at a 20 ms scan; scaled by the
                                        // time between readings so a slower scan (standby) responds as quickly
    uint16_t _defaultSpanMv = 1200;     // no finger to touching (reflected IR, mV) before calibration
    uint16_t _noiseMv = 25;             // above the no-finger level this is still 0 (it follows the noise down)
    float _baseRiseS = 30;              // time constant of the no-finger level rising
    uint16_t _minSpanMv = 50;           // a calibrated range narrower than this isn't used
    bool _fallsWhenPressed[NUM_IR] = {};    // the reflected reading falls when pressed (IR3 with a wall between
                                            // emitter and receiver) rather than rising

    // Settings (actions; saved in NVS)
    uint8_t _pressThresh[NUM_IR] = {70, 70, 70};    // pressed when prox rises above this (per sensor; the config
    uint8_t _releaseThresh[NUM_IR] = {50, 50, 50};  // and the actions take one value for all or one per sensor)
    void setThreshFromConfig(const char* pKey, uint8_t* pThresh);
    uint16_t _rangeMinMv[NUM_IR] = {};  // calibrated range of reflected IR per channel (its span is used)
    uint16_t _rangeMaxMv[NUM_IR] = {};
    bool _calibrated = false;
    RaftJsonNVS _savedSettings{"paniclight"};
    void loadSettings();
    void saveSettings();

    // Calibration in progress
    bool _autoRange = false;
    uint16_t _trackMinMv[NUM_IR] = {};
    uint16_t _trackMaxMv[NUM_IR] = {};

    // Readings
    uint32_t _lastIrCycles = 0;
    float _irSmooth[NUM_IR] = {};
    float _baseMv[NUM_IR] = {};         // learned no-finger level
    uint32_t _lastUpdateMs = 0;
    uint16_t _ir[NUM_IR] = {};
    uint16_t _dark[NUM_IR] = {};
    uint8_t _prox[NUM_IR] = {};
    uint8_t _pressedMask = 0;
    uint32_t _pressCount[NUM_IR] = {};  // presses since restart: a press between two polls isn't missed (presses0-2)
    uint16_t _ambMv = 0;
    uint8_t _near = 0;
    bool _haveReadings = false;

    // One-off check of the sensors, logged checkAfterMs after start: the top-side parts (IR3, ambient) weren't fitted
    // on the first board, and IR3's emitter may be fitted reversed
    uint32_t _checkAfterMs = 3000;
    uint32_t _setupMs = 0;
    bool _checked = false;
    void checkSensors();

    // Published status
    std::vector<uint8_t> _status;
    uint32_t _statusChangeMs = 0;
    uint32_t _lastPubMs = 0;
    uint32_t _lastSentMs = 0;
    uint16_t _sentIr[NUM_IR] = {};      // values in the last report (for the change threshold)
    uint16_t _sentAmb = 0;
    bool significantChange(uint32_t nowMs) const;
    bool _pendingPublish = false;

    // Subscriber (DeviceManager's dispatcher)
    RaftDeviceDataChangeCB _dataChangeCB = nullptr;
    const void* _pDataChangeCBInfo = nullptr;

    // Helpers
    void update();
    uint8_t normalise(uint32_t chan, uint16_t irMv) const;
    void formStatus(std::vector<uint8_t>& status) const;
    void publish(uint32_t nowMs);
    static constexpr uint32_t STATUS_LEN = 12;

    static constexpr const char* MODULE_PREFIX = "PanicButtonLight";
};
