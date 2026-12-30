////////////////////////////////////////////////////////////////////////////////
//
// PanicButtonPower.h
//
// The PanicButton's power state as a Raft device (static, created from DevMan.Devices
// with "class": "PanicButtonPower"):
// - the power button (long press switches off);
// - USB present (from the analog scanner, PanicButtonAnalog);
// - charging (the charger's CHRG output);
// - the battery (from the fuel gauge, through DeviceManager named values),
//   including whether one is fitted;
// - standby when idle on battery: Wi-Fi paused, the LEDs dark, the IR scan slowed, woken by any activity (the
//   big button, the power button, USB); fully off after standbyMin in standby or at low battery;
// - auto-off, and the shutdown sequence.
//
// On v0.1 the 3.3 V regulator is enabled by the button (while pressed) or by
// POWER_EN (GPIO42), which the bootloader latches high. USB doesn't enable it,
// so dropping POWER_EN switches the board off even on USB.
//
////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <vector>
#include <atomic>
#include "RaftDevice.h"
#include "RaftJsonNVS.h"

class PanicButtonPower : public RaftDevice
{
public:
    PanicButtonPower(const char* pDeviceClassName, const char* pConfigStr);
    virtual ~PanicButtonPower();

    // Create function (for the device factory)
    static RaftDevice* create(const char* pClassName, const char* pDevConfigJson)
    {
        return new PanicButtonPower(pClassName, pDevConfigJson);
    }

    // In standby (any task): the main loop sleeps between passes then, as Raft's never does
    static bool inStandby() { return _standbyNow.load(); }
    static constexpr uint32_t STANDBY_LOOP_SLEEP_MS = 10;

    // RaftDevice overrides
    virtual void setup() override;
    virtual void loop() override;
    virtual String getStatusJSON() const override;
    virtual std::vector<uint8_t> getStatusBinary() const override;
    virtual String getDebugJSON(bool includeBraces) const override;
    virtual uint32_t getDeviceInfoTimestampMs(bool includeElemOnlineStatusChanges, bool includePollDataUpdates) const override;
    virtual bool getDeviceTypeRecord(DeviceTypeRecordDynamic& devTypeRec) const override;
    virtual String getConfiguredDeviceType() const override { return "PanicButtonPower"; }
    virtual RaftRetCode sendCmdBinary(uint32_t formatCode, const uint8_t* pData, uint32_t dataLen) override;
    virtual double getNamedValue(const char* pParam, bool& isFresh) const override;

    // Command opcodes (first byte of a binary command = an action's "w")
    static constexpr uint8_t CMD_POWER_OFF = 0x01;          // -
    static constexpr uint8_t CMD_IDLE_OFF_S = 0x02;         // seconds (uint16 LE), 0 = never
    static constexpr uint8_t CMD_IDLE_OFF_CONN_S = 0x03;    // seconds (uint16 LE) while a BLE client is connected
    static constexpr uint8_t CMD_CRITICAL_OFF_S = 0x04;     // seconds (uint16 LE) at critical battery
    static constexpr uint8_t CMD_STANDBY_MIN = 0x05;        // minutes (uint16 LE) in standby before off, 0 = no standby
    static constexpr uint8_t CMD_STANDBY_TEST = 0x06;       // seconds (uint16 LE): standby now, even on USB, then awake

    // Power state
    enum PowerState : uint8_t
    {
        STATE_ON = 0,
        STATE_LOW_BATT,
        STATE_CRITICAL,
        STATE_SHUTTING_DOWN
    };

    // Battery presence
    enum BattPresence : uint8_t
    {
        BATT_UNKNOWN = 0,
        BATT_PRESENT,
        BATT_NONE
    };

private:
    // Config
    int _btnPin = 8;                    // BTN_PRESS, low while pressed
    int _chrgPin = 40;                  // TP4065 CHRG, open drain, low while charging
    int _powerEnPin = 42;               // POWER_EN latch (held by the bootloader hook)
    uint32_t _longPressMs = 2000;
    uint32_t _btnDebounceMs = 30;
    uint32_t _usbThreshMv = 1500;       // USB present above this on mux Y6 (half of USB 5 V)
    String _gaugeDevice = "1_36";       // fuel gauge (MAX17048) device ID or name
    String _stripDevice = "1_37";       // touch strip, for activity
    String _lightDevice = "";           // light device (the plunger's pressed flag), for activity
    String _lightPressed = "pressed";   // its named value: "pressed" (any sensor) or "pressed2" (IR3 only)
    String _lightPresses = "presses";   // ... and its press count ("presses" / "presses2"): a tap between polls counts
    double _lastPresses = -1;
    String _modesDevice = "";           // mode engine (busy while an action runs), for activity
    String _synthDevice = "synth";      // synth, for activity and to silence it on shutdown
    uint32_t _lowBattPct = 15;
    uint32_t _critBattPct = 5;
    uint32_t _pubMs = 200;
    uint32_t _noBattRangeMv = 80;       // on USB, a battery voltage that moves more than this in noBattWindowMs = no battery
    uint32_t _noBattWindowMs = 10000;

    uint32_t _lowBattVolPct = 60;       // synth volume cap at low battery (% of its maximum)
    uint32_t _critVolPct = 30;          // ... at critical battery

    // Settings (changed by actions, saved in NVS: they override the config)
    uint32_t _idleOffS = 600;           // auto-off on battery after this long idle (0 = never)
    uint32_t _idleOffConnS = 1200;      // ... while a BLE client is connected
    uint32_t _criticalOffS = 300;       // ... at critical battery
    uint32_t _standbyMin = 480;         // idle on battery goes to standby, and off after this long in it (0: off at once)
    RaftJsonNVS _savedSettings{"panicpower"};
    // Diagnostics for the power-off problem: why the chip last reset, and how often the latch was put back
    int _resetReason = 0;
    uint32_t _relatches = 0;
    bool _waitingLogged = false;
    void loadSettings();
    void saveSettings();

    // Inputs
    bool _usb = false;
    bool _charging = false;             // debounced; false while CHRG is toggling (no battery)

    // CHRG (charger status): with no cell fitted the charger's CHRG output toggles at random. A level must hold
    // for chrgStableMs to count, and chrgToggleLimit changes within chrgWindowMs mark it unstable (no battery)
    // for chrgUnstableHoldMs
    uint32_t _chrgStableMs = 1000;
    uint32_t _chrgWindowMs = 5000;
    uint32_t _chrgToggleLimit = 3;
    uint32_t _chrgUnstableHoldMs = 15000;
    bool _chrgRaw = false;
    uint32_t _chrgRawChangeMs = 0;
    uint32_t _chrgWindowStartMs = 0;
    uint32_t _chrgToggles = 0;
    uint32_t _chrgUnstableMs = 0;       // when CHRG was last found toggling (0 = not)
    uint32_t _chrgTogglesTotal = 0;
    bool chrgUnstable(uint32_t nowMs) const;
    bool _btn = false;
    bool _btnRaw = false;
    uint32_t _btnRawChangeMs = 0;
    bool _btnReleasedSinceBoot = false; // the press that switched the board on isn't a long press
    uint32_t _btnPressStartMs = 0;
    uint16_t _usbMv = 0;
    uint16_t _btnMv = 0;
    uint16_t _verMv = 0;

    // Battery
    bool _gaugeValid = false;
    float _battV = 0;
    float _battPct = 0;
    BattPresence _battPresence = BATT_UNKNOWN;
    float _windowMinV = 0;
    float _windowMaxV = 0;
    uint32_t _windowStartMs = 0;
    uint32_t _lastGaugeReadMs = 0;

    // Activity and auto-off
    uint32_t _lastActivityMs = 0;
    uint32_t _lastRxIdleSecs = 0xffffffff;
    uint32_t _criticalSinceMs = 0;
    uint32_t _idleOffInS = 0xffff;      // seconds until auto-off (0xffff = not counting)
    bool _bleConnected = false;
    uint32_t _lastActivityCheckMs = 0;

    // What counted as activity (diagnostics for auto-off; counted on battery only, kept until restart)
    enum ActivitySource : uint8_t { ACT_BUTTON = 0, ACT_STRIP, ACT_SYNTH, ACT_RX, ACT_BLE, ACT_ACTION, ACT_RELATCH, ACT_PLUNGER, ACT_MODES, ACT_COUNT };
    static constexpr const char* ACT_NAMES[ACT_COUNT] = {"btn", "strip", "synth", "rx", "ble", "action", "relatch", "plunger", "modes"};
    uint32_t _actCounts[ACT_COUNT] = {};
    int _lastActSource = -1;
    uint32_t _battMs = 0;               // time on battery since restart
    uint32_t _lastBattTickMs = 0;
    uint32_t _maxIdleS = 0;             // longest idle reached on battery
    uint32_t _usbChanges = 0;
    uint16_t _battUsbMvMax = 0;         // highest USB reading while on battery
    void markActivity(ActivitySource src, uint32_t nowMs);

    // Fuel gauge reset (its RI flag: it has lost power, e.g. the cell was disconnected): its init is run again and
    // the flag cleared
    uint32_t _lastGaugeResetMs = 0;
    uint32_t _gaugeResets = 0;
    std::atomic<bool> _gaugeReInitDone{false};
    void checkGaugeReset(uint32_t nowMs);
    void clearGaugeResetFlag();

    // Synth volume cap (lowered at low battery)
    uint32_t _volCapPct = 0;            // as last sent (0 = not sent yet)
    void applyVolumeCap();

    // Standby (idle on battery): Wi-Fi paused and the IR scan slowed to standbyScanMs; the LEDs, the mic and the
    // mode engine see the "standby" named value. Activity asks for a wake (wakeWanted), done in loop() as Wi-Fi
    // control has to be on the main task
    uint32_t _standbyScanMs = 50;
    uint32_t _normalScanMs = 20;
    bool _standby = false;
    static inline std::atomic<bool> _standbyNow{false};
    bool _wakeWanted = false;
    int _wakeSource = -1;               // what woke it last (an ActivitySource, -2 USB)
    uint32_t _standbySinceMs = 0;
    uint32_t _standbyCount = 0;
    uint32_t _standbyTotalMs = 0;
    std::atomic<uint32_t> _standbyTestReqS{0};  // a test standby asked for (any task), started in loop()
    uint32_t _standbyTestS = 0;         // a test standby is running: it ignores USB and ends after this long
    // Drain on battery, from the gauge's charge rate (%/hour, negative discharging), averaged in standby and awake
    // separately since restart; and the battery when the last standby began
    double _rateSum[2] = {0, 0};
    uint32_t _rateCount[2] = {0, 0};
    float _standbyStartPct = 0;
    float _standbyStartV = 0;
    void enterStandby(uint32_t nowMs);
    void exitStandby(uint32_t nowMs);

    // State and shutdown
    PowerState _state = STATE_ON;
    uint32_t _shutdownStartMs = 0;
    String _shutdownReason;
    bool _latchDropped = false;
    bool _btnReleasedAfterLatch = false;    // a press after this is a fresh press: "on again"
    void setPowerLatch(bool on);

    // Published status
    std::vector<uint8_t> _status;
    uint32_t _statusChangeMs = 0;
    uint32_t _lastStatusCheckMs = 0;

    // Helpers
    void readInputs(uint32_t nowMs);
    void readBattery(uint32_t nowMs);
    void checkActivity(uint32_t nowMs);
    void updateState(uint32_t nowMs);
    void startShutdown(const char* pReason);
    void serviceShutdown(uint32_t nowMs);
    void formStatus(std::vector<uint8_t>& status) const;
    double namedValue(const String& device, const char* pParam, bool& isValid) const;
    static constexpr uint32_t STATUS_LEN = 16;

    static constexpr const char* MODULE_PREFIX = "PanicButtonPower";
};
