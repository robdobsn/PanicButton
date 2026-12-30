////////////////////////////////////////////////////////////////////////////////
//
// PanicButtonPower.cpp
//
////////////////////////////////////////////////////////////////////////////////

#include "PanicButtonPower.h"
#include <algorithm>
#include <math.h>
#include "RaftUtils.h"
#include "RaftJson.h"
#include "DeviceManager.h"
#include "DeviceTypeRecordDynamic.h"
#include "SysManagerIF.h"
#include "PanicButtonAnalog.h"
#include "RaftBusSystem.h"
#include "NetworkSystem.h"
#include "driver/gpio.h"
#include "esp_system.h"

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Constructor
PanicButtonPower::PanicButtonPower(const char* pDeviceClassName, const char* pConfigStr)
    : RaftDevice(pDeviceClassName, pConfigStr)
{
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Destructor
PanicButtonPower::~PanicButtonPower()
{
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Setup: config and pins
void PanicButtonPower::setup()
{
    RaftDevice::setup();

    // Config (defaults are the v0.1 board's)
    _btnPin = deviceConfig.getInt("btnPin", _btnPin);
    _chrgPin = deviceConfig.getInt("chrgPin", _chrgPin);
    _chrgStableMs = deviceConfig.getLong("chrgStableMs", _chrgStableMs);
    _chrgWindowMs = std::max<uint32_t>(500, deviceConfig.getLong("chrgWindowMs", _chrgWindowMs));
    _chrgToggleLimit = std::max<uint32_t>(2, deviceConfig.getLong("chrgToggleLimit", _chrgToggleLimit));
    _chrgUnstableHoldMs = deviceConfig.getLong("chrgUnstableHoldMs", _chrgUnstableHoldMs);
    _powerEnPin = deviceConfig.getInt("powerEnPin", _powerEnPin);
    _longPressMs = deviceConfig.getLong("longPressMs", _longPressMs);
    _usbThreshMv = deviceConfig.getLong("usbThreshMv", _usbThreshMv);
    _gaugeDevice = deviceConfig.getString("gauge", _gaugeDevice.c_str());
    _stripDevice = deviceConfig.getString("strip", _stripDevice.c_str());
    _lightDevice = deviceConfig.getString("light", _lightDevice.c_str());
    _lightPressed = deviceConfig.getString("lightPressed", _lightPressed.c_str());
    _lightPresses = _lightPressed;
    _lightPresses.replace("pressed", "presses");
    _modesDevice = deviceConfig.getString("modes", _modesDevice.c_str());
    _synthDevice = deviceConfig.getString("synth", _synthDevice.c_str());
    _lowBattPct = deviceConfig.getLong("lowBattPct", _lowBattPct);
    _critBattPct = deviceConfig.getLong("critBattPct", _critBattPct);
    _pubMs = std::clamp<uint32_t>((uint32_t)deviceConfig.getLong("pubMs", _pubMs), 20, 10000);
    _lowBattVolPct = deviceConfig.getLong("lowBattVolPct", _lowBattVolPct);
    _critVolPct = deviceConfig.getLong("critVolPct", _critVolPct);
    _idleOffS = deviceConfig.getLong("idleOffS", _idleOffS);
    _idleOffConnS = deviceConfig.getLong("idleOffConnS", _idleOffConnS);
    _criticalOffS = deviceConfig.getLong("criticalOffS", _criticalOffS);
    _standbyMin = deviceConfig.getLong("standbyMin", _standbyMin);
    _standbyScanMs = std::clamp<uint32_t>((uint32_t)deviceConfig.getLong("standbyScanMs", _standbyScanMs), 20, 500);
    loadSettings();

    // Button (active low) and charger status (open drain, low while charging): inputs with pull-ups
    if (_btnPin >= 0)
    {
        gpio_reset_pin((gpio_num_t)_btnPin);
        gpio_set_direction((gpio_num_t)_btnPin, GPIO_MODE_INPUT);
        gpio_set_pull_mode((gpio_num_t)_btnPin, GPIO_PULLUP_ONLY);
    }
    if (_chrgPin >= 0)
    {
        gpio_reset_pin((gpio_num_t)_chrgPin);
        gpio_set_direction((gpio_num_t)_chrgPin, GPIO_MODE_INPUT);
        gpio_set_pull_mode((gpio_num_t)_chrgPin, GPIO_PULLUP_ONLY);
    }

    // The press that switched the board on isn't a long press: one counts only after a release
    uint32_t nowMs = millis();
    _btnRaw = _btn = (_btnPin >= 0) && (gpio_get_level((gpio_num_t)_btnPin) == 0);
    _btnRawChangeMs = nowMs;
    _btnReleasedSinceBoot = !_btn;
    _lastActivityMs = nowMs;

    formStatus(_status);
    _statusChangeMs = nowMs;
    _resetReason = (int)esp_reset_reason();
    LOG_I(MODULE_PREFIX, "setup btn %d chrg %d powerEn %d longPressMs %d usbThreshMv %d gauge %s idleOffS %d connS %d critS %d standbyMin %d "
                "btnAtBoot %d resetReason %d (1 power-on, 3 sw, 4 panic, 5/6/7 wdt, 9 brownout, 11 usb, 14 power glitch) relatches %u",
                _btnPin, _chrgPin, _powerEnPin, (int)_longPressMs, (int)_usbThreshMv, _gaugeDevice.c_str(),
                (int)_idleOffS, (int)_idleOffConnS, (int)_criticalOffS, (int)_standbyMin, _btn, _resetReason, (unsigned)_relatches);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Loop: inputs, battery, activity, state, shutdown and status for publishing
void PanicButtonPower::loop()
{
    uint32_t nowMs = millis();
    readInputs(nowMs);
    readBattery(nowMs);
    checkActivity(nowMs);
    if (_standby && _wakeWanted)
        exitStandby(nowMs);
    updateState(nowMs);
    if (_state == STATE_SHUTTING_DOWN)
        serviceShutdown(nowMs);

    // Status changed?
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

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Button (debounced, long press), charger status and the analog inputs
void PanicButtonPower::readInputs(uint32_t nowMs)
{
    // Button
    if (_btnPin >= 0)
    {
        bool raw = gpio_get_level((gpio_num_t)_btnPin) == 0;
        if (raw != _btnRaw)
        {
            _btnRaw = raw;
            _btnRawChangeMs = nowMs;
        }
        if ((_btnRaw != _btn) && Raft::isTimeout(nowMs, _btnRawChangeMs, _btnDebounceMs))
        {
            _btn = _btnRaw;
            LOG_I(MODULE_PREFIX, "button %s (btnMv %d)%s", _btn ? "pressed" : "released", _btnMv,
                        (_btn && !_btnReleasedSinceBoot) ? " - the press that switched on, not a long press" : "");
            if (_btn)
            {
                _btnPressStartMs = nowMs;
                markActivity(ACT_BUTTON, nowMs);
            }
            else
            {
                _btnReleasedSinceBoot = true;
            }
        }
        if (_btn && _btnReleasedSinceBoot && (_state != STATE_SHUTTING_DOWN) &&
                    Raft::isTimeout(nowMs, _btnPressStartMs, _longPressMs))
            startShutdown("button");
    }

    // Charger
    if (_chrgPin >= 0)
    {
        bool raw = gpio_get_level((gpio_num_t)_chrgPin) == 0;
        if (raw != _chrgRaw)
        {
            _chrgRaw = raw;
            _chrgRawChangeMs = nowMs;
            _chrgToggles++;
            _chrgTogglesTotal++;
        }
        if (Raft::isTimeout(nowMs, _chrgWindowStartMs, _chrgWindowMs))
        {
            if (_chrgToggles >= _chrgToggleLimit)
            {
                if (!chrgUnstable(nowMs))
                    LOG_I(MODULE_PREFIX, "CHRG toggling (%d changes in %dms): no battery", (int)_chrgToggles, (int)_chrgWindowMs);
                _chrgUnstableMs = nowMs ? nowMs : 1;
            }
            _chrgToggles = 0;
            _chrgWindowStartMs = nowMs;
        }
        if (chrgUnstable(nowMs))
            _charging = false;
        else if (Raft::isTimeout(nowMs, _chrgRawChangeMs, _chrgStableMs))
            _charging = _chrgRaw;
    }

    // Analog: USB present, button level, board version
    PanicButtonAnalog& analog = PanicButtonAnalog::instance();
    bool valid = false;
    int mv = analog.getChannelMv(PanicButtonAnalog::CH_USB, valid, 1000);
    if (valid)
    {
        _usbMv = mv;
        bool usb = (uint32_t)mv > _usbThreshMv;
        if (usb != _usb)
        {
            _usbChanges++;
            LOG_I(MODULE_PREFIX, "USB %s (usbMv %d)", usb ? "connected" : "disconnected", mv);
        }
        _usb = usb;
        if (!_usb)
            _battUsbMvMax = std::max<uint16_t>(_battUsbMvMax, (uint16_t)mv);
    }
    mv = analog.getChannelMv(PanicButtonAnalog::CH_BUTTON, valid, 1000);
    if (valid)
        _btnMv = mv;
    mv = analog.getChannelMv(PanicButtonAnalog::CH_VERSION, valid, 1000);
    if (valid)
        _verMv = mv;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Whether CHRG has been toggling recently (no battery fitted)
bool PanicButtonPower::chrgUnstable(uint32_t nowMs) const
{
    return (_chrgUnstableMs != 0) && !Raft::isTimeout(nowMs, _chrgUnstableMs, _chrgUnstableHoldMs);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Battery from the fuel gauge (once a second), and whether one is fitted
/// @note With no cell fitted the gauge reads the charger's output: a voltage that moves by much more than a cell's
///       would. On battery power a battery is fitted (the board is running)
void PanicButtonPower::readBattery(uint32_t nowMs)
{
    if (!Raft::isTimeout(nowMs, _lastGaugeReadMs, 1000))
        return;
    _lastGaugeReadMs = nowMs;
    bool vValid = false, pValid = false;
    double v = namedValue(_gaugeDevice, "voltage", vValid);
    double pct = namedValue(_gaugeDevice, "charge", pValid);
    _gaugeValid = vValid && pValid && (v > 0.5);
    if (!_gaugeValid)
    {
        _battPresence = BATT_UNKNOWN;
        return;
    }
    _battV = v;
    _battPct = pct;
    checkGaugeReset(nowMs);
    if (!_usb)
    {
        bool rValid = false;
        double rate = namedValue(_gaugeDevice, "chargeRate", rValid);
        if (rValid)
        {
            _rateSum[_standby ? 1 : 0] += rate;
            _rateCount[_standby ? 1 : 0]++;
        }
        _battPresence = BATT_PRESENT;
        _windowStartMs = 0;
        return;
    }

    // On USB with CHRG toggling: no battery
    if (chrgUnstable(nowMs))
    {
        if (_battPresence != BATT_NONE)
            LOG_I(MODULE_PREFIX, "battery not fitted (charger status toggling on USB)");
        _battPresence = BATT_NONE;
        _windowStartMs = 0;
        return;
    }

    // On USB: the voltage's range over a window
    if (_windowStartMs == 0)
    {
        _windowStartMs = nowMs;
        _windowMinV = _windowMaxV = _battV;
        return;
    }
    _windowMinV = std::min(_windowMinV, _battV);
    _windowMaxV = std::max(_windowMaxV, _battV);
    uint32_t rangeMv = (uint32_t)lroundf((_windowMaxV - _windowMinV) * 1000);
    if (rangeMv > _noBattRangeMv)
    {
        if (_battPresence != BATT_NONE)
            LOG_I(MODULE_PREFIX, "battery not fitted (gauge voltage moved %dmV on USB)", (int)rangeMv);
        _battPresence = BATT_NONE;
        _windowStartMs = 0;
    }
    else if (Raft::isTimeout(nowMs, _windowStartMs, _noBattWindowMs))
    {
        if (_battPresence != BATT_PRESENT)
            LOG_I(MODULE_PREFIX, "battery fitted (gauge voltage steady within %dmV on USB)", (int)rangeMv);
        _battPresence = BATT_PRESENT;
        _windowStartMs = 0;
    }
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Activity: a strip touch, the synth sounding, a message from a client, a BLE client connecting (the
///        button is handled in readInputs, and actions to this device in sendCmdBinary)
void PanicButtonPower::checkActivity(uint32_t nowMs)
{
    if (!Raft::isTimeout(nowMs, _lastActivityCheckMs, 250))
        return;
    _lastActivityCheckMs = nowMs;

    // Strip touched
    bool valid = false;
    double loc = namedValue(_stripDevice, "loc", valid);
    if (valid && (loc < 65535))
        markActivity(ACT_STRIP, nowMs);

    // Synth sounding (notes from any client or script)
    double synthIdleMs = namedValue(_synthDevice, "idleMs", valid);
    if (valid && (synthIdleMs < 1000))
        markActivity(ACT_SYNTH, nowMs);

    // The plunger (an IR sensor's pressed flag) and the mode engine running an action
    double pressed = namedValue(_lightDevice, _lightPressed.c_str(), valid);
    if (valid && (pressed != 0))
        markActivity(ACT_PLUNGER, nowMs);
    double presses = namedValue(_lightDevice, _lightPresses.c_str(), valid);
    if (valid)
    {
        if ((_lastPresses >= 0) && (presses != _lastPresses))
            markActivity(ACT_PLUNGER, nowMs);
        _lastPresses = presses;
    }
    double busy = namedValue(_modesDevice, "busy", valid);
    if (valid && (busy != 0))
        markActivity(ACT_MODES, nowMs);

    // Messages from clients, and BLE connections
    SysManagerIF* pSysManager = _pDeviceManager ? _pDeviceManager->getSysManager() : nullptr;
    if (pSysManager)
    {
        double rxIdleSecs = pSysManager->getNamedValue(nullptr, "RxIdleSecs", valid);
        if (valid && (rxIdleSecs < 1))
            markActivity(ACT_RX, nowMs);
        bool connected = pSysManager->getNamedValue("BLEMan", "connected", valid) != 0;
        if (valid && connected && !_bleConnected)
            markActivity(ACT_BLE, nowMs);
        _bleConnected = valid && connected;
    }
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Something counts as activity: restart the idle time (and, on battery, count what it was)
void PanicButtonPower::markActivity(ActivitySource src, uint32_t nowMs)
{
    _lastActivityMs = nowMs;
    if (_standby && !_wakeWanted)
    {
        _wakeWanted = true;
        _wakeSource = src;
    }
    if (_usb)
        return;
    _actCounts[src]++;
    if (_lastActSource != (int)src)
        LOG_I(MODULE_PREFIX, "activity: %s", ACT_NAMES[src]);
    _lastActSource = src;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Battery state and auto-off (on battery only)
void PanicButtonPower::updateState(uint32_t nowMs)
{
    if (_state == STATE_SHUTTING_DOWN)
        return;

    // Battery level (on battery, with the gauge's figure; a little hysteresis going up)
    PowerState state = STATE_ON;
    if (!_usb && _gaugeValid)
    {
        uint32_t pct = (uint32_t)std::max(0.0f, _battPct);
        uint32_t upMargin = (_state == STATE_ON) ? 0 : 3;
        if (pct <= _critBattPct + ((_state == STATE_CRITICAL) ? upMargin : 0))
            state = STATE_CRITICAL;
        else if (pct <= _lowBattPct + ((_state != STATE_ON) ? upMargin : 0))
            state = STATE_LOW_BATT;
    }
    if (state != _state)
        LOG_I(MODULE_PREFIX, "state %s battery %.0f%% %.3fV", state == STATE_ON ? "on" : state == STATE_LOW_BATT ? "lowBatt" : "critical",
                    _battPct, _battV);
    _state = state;
    applyVolumeCap();

    // Critical battery: off after criticalOffS
    if (_state == STATE_CRITICAL)
    {
        if (_criticalSinceMs == 0)
            _criticalSinceMs = nowMs ? nowMs : 1;
        if ((_criticalOffS > 0) && Raft::isTimeout(nowMs, _criticalSinceMs, _criticalOffS * 1000))
        {
            startShutdown("critical battery");
            return;
        }
    }
    else
    {
        _criticalSinceMs = 0;
    }

    // Standby: woken by USB (no standby on USB); off at low battery or after standbyMin; Wi-Fi kept paused (it is
    // resumed when a BLE client disconnects, if pauseWiFiforBLE is set)
    uint32_t testS = _standbyTestReqS.exchange(0);
    if (testS && !_standby)
    {
        enterStandby(nowMs);
        _standbyTestS = testS;
        LOG_I(MODULE_PREFIX, "standby test for %us", (unsigned)testS);
    }
    if (_standby)
    {
        _idleOffInS = 0;
        if (_standbyTestS)
        {
            if (Raft::isTimeout(nowMs, _standbySinceMs, _standbyTestS * 1000))
            {
                _wakeSource = -3;
                exitStandby(nowMs);
            }
            else if (!networkSystem.isPaused() && !_bleConnected)
                networkSystem.pauseWiFi(true);
            return;
        }
        if (_usb)
        {
            _wakeSource = -2;
            exitStandby(nowMs);
        }
        else if (_state != STATE_ON)
            startShutdown("low battery in standby");
        else if ((_standbyMin > 0) && Raft::isTimeout(nowMs, _standbySinceMs, _standbyMin * 60000))
            startShutdown("standby time");
        else if (!networkSystem.isPaused() && !_bleConnected)
            networkSystem.pauseWiFi(true);
        return;
    }

    // Idle: standby (or off) after the idle time, on battery only
    if (!_usb && (_lastBattTickMs != 0))
        _battMs += nowMs - _lastBattTickMs;
    _lastBattTickMs = nowMs;
    uint32_t limitS = _bleConnected ? _idleOffConnS : _idleOffS;
    if (_usb || (limitS == 0))
    {
        _idleOffInS = 0xffff;
        return;
    }
    uint32_t idleS = (nowMs - _lastActivityMs) / 1000;
    _maxIdleS = std::max(_maxIdleS, idleS);
    _idleOffInS = std::min<uint32_t>((idleS >= limitS) ? 0 : (limitS - idleS), 0xfffe);
    if (idleS >= limitS)
    {
        if (_standbyMin > 0)
            enterStandby(nowMs);
        else
            startShutdown("idle");
    }
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Standby: Wi-Fi paused (the biggest draw), the IR scan slowed so a press of the big button is still caught;
///        the LEDs and the mic follow the "standby" named value. No light sleep: USB stays up for programming
void PanicButtonPower::enterStandby(uint32_t nowMs)
{
    _standby = true;
    _standbyNow = true;
    _wakeWanted = false;
    _standbySinceMs = nowMs;
    _standbyCount++;
    _standbyStartPct = _battPct;
    _standbyStartV = _battV;
    _normalScanMs = PanicButtonAnalog::instance().getScanMs();
    PanicButtonAnalog::instance().setScanMs(_standbyScanMs);
    networkSystem.pauseWiFi(true);
    LOG_I(MODULE_PREFIX, "standby (idle %us; off after %u min in standby or at low battery) battery %.0f%% %.3fV",
                (unsigned)((nowMs - _lastActivityMs) / 1000), (unsigned)_standbyMin, _battPct, _battV);
}

void PanicButtonPower::exitStandby(uint32_t nowMs)
{
    uint32_t forMs = nowMs - _standbySinceMs;
    _standbyTotalMs += forMs;
    _standby = false;
    _standbyNow = false;
    _standbyTestS = 0;
    _wakeWanted = false;
    _lastActivityMs = nowMs;
    PanicButtonAnalog::instance().setScanMs(_normalScanMs);
    // Wi-Fi back, unless a BLE client is connected and SysManager keeps it paused for that (it resumes it after)
    if (!_bleConnected)
        networkSystem.pauseWiFi(false);
    LOG_I(MODULE_PREFIX, "awake (%s) after %us in standby, battery %.0f%% %.3fV",
                _wakeSource == -2 ? "usb" : _wakeSource == -3 ? "test over" : ((_wakeSource >= 0) && (_wakeSource < ACT_COUNT)) ? ACT_NAMES[_wakeSource] : "?",
                (unsigned)(forMs / 1000), _battPct, _battV);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Start the shutdown sequence: silence the synth, then (in serviceShutdown) drop the power latch
void PanicButtonPower::startShutdown(const char* pReason)
{
    if (_state == STATE_SHUTTING_DOWN)
        return;
    _state = STATE_SHUTTING_DOWN;
    _shutdownStartMs = millis();
    _shutdownReason = pReason;
    _latchDropped = false;
    _btnReleasedAfterLatch = false;
    _waitingLogged = false;
    LOG_I(MODULE_PREFIX, "shutdown (%s)", pReason);
    if (_pDeviceManager)
        _pDeviceManager->sendDeviceAction(_synthDevice, "allOff", {});
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Drive the POWER_EN latch (the pad is held so the level survives resets; while held, writes don't reach
///        the pad, so the hold is released before a write and re-applied after)
void PanicButtonPower::setPowerLatch(bool on)
{
    if (_powerEnPin < 0)
        return;
    if (on)
    {
        gpio_set_level((gpio_num_t)_powerEnPin, 1);
        gpio_hold_en((gpio_num_t)_powerEnPin);
    }
    else
    {
        gpio_set_level((gpio_num_t)_powerEnPin, 0);
        gpio_hold_dis((gpio_num_t)_powerEnPin);
    }
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Shutdown: after a moment (the status is published and the synth releases), drop the latch. The board
///        goes off then, or when the button is released (it holds the regulator on while pressed) - on battery
///        the hold capacitor (R28/C15) keeps it running dark for a few seconds more. A fresh press of the button
///        in that time means "on again": latch and carry on. If it is still running a while after the release,
///        USB is powering it: latch again and carry on
void PanicButtonPower::serviceShutdown(uint32_t nowMs)
{
    if (!_latchDropped)
    {
        if (!Raft::isTimeout(nowMs, _shutdownStartMs, 300))
            return;
        setPowerLatch(false);
        _latchDropped = true;
        _btnReleasedAfterLatch = !_btn;
        _shutdownStartMs = nowMs;
        LOG_I(MODULE_PREFIX, "power latch dropped%s", _btn ? " - off when the button is released" : "");
        return;
    }
    if (_btn)
    {
        // A press that started after the button was seen released (so not the long hold that switched off)
        // while the board is still running: it is to be on again
        if (_btnReleasedAfterLatch)
        {
            setPowerLatch(true);
            LOG_I(MODULE_PREFIX, "power off (%s) cancelled - button pressed again while still running - on again", _shutdownReason.c_str());
            _state = STATE_ON;
            markActivity(ACT_BUTTON, nowMs);
            return;
        }
        // The button holds the regulator on, so the clock for "still running" starts when it is released:
        // a release after a long hold must not re-latch the power at once
        _shutdownStartMs = nowMs;
        return;
    }
    _btnReleasedAfterLatch = true;
    if (!Raft::isTimeout(nowMs, _shutdownStartMs, 3000))
        return;
    // On battery nothing but the hold capacitor keeps the regulator on once the latch is dropped, so the board
    // is about to die: stay dark and wait rather than latch on again (which is what made a long hold of the
    // button bring the board straight back). Only USB can power the board on regardless, so only then latch
    // again and carry on
    if (!_usb)
    {
        if (Raft::isTimeout(nowMs, _shutdownStartMs, 10000) && !_waitingLogged)
        {
            _waitingLogged = true;
            LOG_W(MODULE_PREFIX, "power off (%s): still running 10 s after the latch dropped on battery - waiting for the hold to decay", _shutdownReason.c_str());
        }
        return;
    }
    setPowerLatch(true);
    _relatches++;
    saveSettings();
    LOG_W(MODULE_PREFIX, "power off (%s) didn't switch the board off (USB powers it) - latched on again (%u so far)", _shutdownReason.c_str(), (unsigned)_relatches);
    _state = STATE_ON;
    markActivity(ACT_RELATCH, nowMs);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Binary command (an action): opcode then values
RaftRetCode PanicButtonPower::sendCmdBinary(uint32_t formatCode, const uint8_t* pData, uint32_t dataLen)
{
    if (!pData || (dataLen == 0))
        return RAFT_INVALID_DATA;
    auto u16 = [pData]() { return (uint32_t)(pData[1] | (pData[2] << 8)); };
    if (pData[0] != CMD_STANDBY_TEST)
        markActivity(ACT_ACTION, millis());
    switch (pData[0])
    {
        case CMD_POWER_OFF:
            startShutdown("action");
            break;
        case CMD_IDLE_OFF_S:
            if (dataLen < 3) return RAFT_INVALID_DATA;
            _idleOffS = u16();
            saveSettings();
            break;
        case CMD_IDLE_OFF_CONN_S:
            if (dataLen < 3) return RAFT_INVALID_DATA;
            _idleOffConnS = u16();
            saveSettings();
            break;
        case CMD_CRITICAL_OFF_S:
            if (dataLen < 3) return RAFT_INVALID_DATA;
            _criticalOffS = u16();
            saveSettings();
            break;
        case CMD_STANDBY_MIN:
            if (dataLen < 3) return RAFT_INVALID_DATA;
            _standbyMin = u16();
            saveSettings();
            break;
        case CMD_STANDBY_TEST:
            if (dataLen < 3) return RAFT_INVALID_DATA;
            _standbyTestReqS = std::max<uint32_t>(1, u16());
            return RAFT_OK;         // not activity: that would wake it
        default:
            return RAFT_INVALID_OPERATION;
    }
    return RAFT_OK;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Load the saved auto-off settings (from actions) over the config's
void PanicButtonPower::loadSettings()
{
    _idleOffS = _savedSettings.getLong("idleOffS", _idleOffS);
    _idleOffConnS = _savedSettings.getLong("idleOffConnS", _idleOffConnS);
    _criticalOffS = _savedSettings.getLong("criticalOffS", _criticalOffS);
    _standbyMin = _savedSettings.getLong("standbyMin", _standbyMin);
    _relatches = _savedSettings.getLong("relatches", 0);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Save the auto-off settings (written to NVS at once, so nothing is left to flush at shutdown)
void PanicButtonPower::saveSettings()
{
    char json[140];
    snprintf(json, sizeof(json), R"({"idleOffS":%u,"idleOffConnS":%u,"criticalOffS":%u,"standbyMin":%u,"relatches":%u})",
                (unsigned)_idleOffS, (unsigned)_idleOffConnS, (unsigned)_criticalOffS, (unsigned)_standbyMin, (unsigned)_relatches);
    if (!_savedSettings.setJsonDoc(json))
        LOG_W(MODULE_PREFIX, "saveSettings failed");
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief The fuel gauge's reset flag (RI, status bit 0) is set when it powers up, e.g. after the cell was
///        disconnected. Its init (CONFIG, VALRT) is run again, then the flag is cleared (STATUS written 0). At most
///        once every 10 s, as the flag reads set until the next poll
void PanicButtonPower::checkGaugeReset(uint32_t nowMs)
{
    if (_gaugeReInitDone.exchange(false))
        clearGaugeResetFlag();
    bool valid = false;
    uint32_t status = (uint32_t)namedValue(_gaugeDevice, "status", valid);
    if (!valid || !(status & 0x01) || ((_lastGaugeResetMs != 0) && !Raft::isTimeout(nowMs, _lastGaugeResetMs, 10000)))
        return;
    _lastGaugeResetMs = nowMs ? nowMs : 1;
    RaftDeviceID deviceID = RaftDeviceID::fromString(_gaugeDevice);
    RaftBus* pBus = deviceID.isValid() ? raftBusSystem.getBusByNumber(deviceID.getBusNum()) : nullptr;
    RaftBusDevicesIF* pDevicesIF = pBus ? pBus->getBusDevicesIF() : nullptr;
    if (!pDevicesIF)
        return;
    _gaugeResets++;
    LOG_I(MODULE_PREFIX, "fuel gauge reset flag set - running its init again and clearing the flag");
    if (!pDevicesIF->requestReInit(deviceID.getAddress(), [this](bool ok) { _gaugeReInitDone = true; }))
        clearGaugeResetFlag();
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Clear the fuel gauge's alert flags, RI included (STATUS, 0x1A, written 0; EnVR stays 0 as set by init)
void PanicButtonPower::clearGaugeResetFlag()
{
    RaftDeviceID deviceID = RaftDeviceID::fromString(_gaugeDevice);
    RaftBus* pBus = deviceID.isValid() ? raftBusSystem.getBusByNumber(deviceID.getBusNum()) : nullptr;
    RaftBusDevicesIF* pDevicesIF = pBus ? pBus->getBusDevicesIF() : nullptr;
    if (pDevicesIF)
        pDevicesIF->sendCmdToDeviceAsync(deviceID, R"({"hexWr":"1a0000"})", nullptr);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Synth volume cap from the battery state (on USB or with the battery fine, none)
void PanicButtonPower::applyVolumeCap()
{
    uint32_t capPct = (_state == STATE_CRITICAL) ? _critVolPct : (_state == STATE_LOW_BATT) ? _lowBattVolPct : 100;
    if ((capPct == _volCapPct) || !_pDeviceManager)
        return;
    if (_pDeviceManager->setNamedValue((_synthDevice + ".volCapPct").c_str(), capPct))
    {
        _volCapPct = capPct;
        LOG_I(MODULE_PREFIX, "synth volume cap %d%%", (int)capPct);
    }
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Named values: usb, charging, btn, batt (0 unknown, 1 fitted, 2 none), battV, battPct, state, idleOffS,
///        pressPct (how far a long press has got)
double PanicButtonPower::getNamedValue(const char* pParam, bool& isFresh) const
{
    isFresh = true;
    if (strcasecmp(pParam, "usb") == 0) return _usb;
    if (strcasecmp(pParam, "charging") == 0) return _charging;
    if (strcasecmp(pParam, "btn") == 0) return _btn;
    if (strcasecmp(pParam, "batt") == 0) return _battPresence;
    if (strcasecmp(pParam, "state") == 0) return _state;
    if (strcasecmp(pParam, "idleOffS") == 0) return _idleOffInS;
    if (strcasecmp(pParam, "rstReason") == 0) return _resetReason;
    if (strcasecmp(pParam, "relatches") == 0) return _relatches;
    if (strcasecmp(pParam, "standby") == 0) return _standby ? 1 : 0;
    if (strcasecmp(pParam, "pressPct") == 0)
    {
        // How far a long press has got (0 when the button isn't held, or for the press that switched the board on)
        if (!_btn || !_btnReleasedSinceBoot || (_longPressMs == 0))
            return 0;
        return std::min<uint32_t>(100, (millis() - _btnPressStartMs) * 100 / _longPressMs);
    }
    isFresh = _gaugeValid;
    if (strcasecmp(pParam, "battV") == 0) return _battV;
    if (strcasecmp(pParam, "battPct") == 0) return _battPct;
    isFresh = false;
    return 0;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief A named value of another device (via DeviceManager: "device.param")
double PanicButtonPower::namedValue(const String& device, const char* pParam, bool& isValid) const
{
    isValid = false;
    if (!_pDeviceManager || (device.length() == 0))
        return 0;
    return _pDeviceManager->getNamedValue((device + "." + pParam).c_str(), isValid);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Form the status bytes (layout matches resp in getDeviceTypeRecord)
void PanicButtonPower::formStatus(std::vector<uint8_t>& status) const
{
    status.clear();
    status.reserve(STATUS_LEN);
    status.push_back(_usb ? 1 : 0);
    status.push_back(_charging ? 1 : 0);
    status.push_back(_btn ? 1 : 0);
    status.push_back(_battPresence);
    status.push_back(_state);
    status.push_back(_gaugeValid ? (uint8_t)std::clamp<int>((int)lroundf(_battPct), 0, 100) : 0);
    uint16_t battMv = _gaugeValid ? (uint16_t)std::clamp<long>(lroundf(_battV * 1000), 0, 65535) : 0;
    auto push16 = [&status](uint16_t v) { status.push_back(v & 0xff); status.push_back(v >> 8); };
    push16(battMv);
    push16((uint16_t)_idleOffInS);
    push16(_usbMv);
    push16(_btnMv);
    push16(_verMv);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Status JSON (as other direct-connect devices: hex of timestamp + status)
String PanicButtonPower::getStatusJSON() const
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
std::vector<uint8_t> PanicButtonPower::getStatusBinary() const
{
    std::vector<uint8_t> data;
    uint16_t timeVal = (uint16_t)(_statusChangeMs & 0xFFFF);
    data.push_back(timeVal >> 8);
    data.push_back(timeVal & 0xff);
    data.insert(data.end(), _status.begin(), _status.end());
    std::vector<uint8_t> binBuf;
    genBinaryDataMsg(binBuf, getDeviceTypeIndex(), DeviceOnlineState::ONLINE, 0, data);
    return binBuf;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Debug JSON
String PanicButtonPower::getDebugJSON(bool includeBraces) const
{
    char buf[360];
    snprintf(buf, sizeof(buf), R"("usb":%d,"chrg":%d,"btn":%d,"batt":%d,"v":%.3f,"pct":%.1f,"state":%d,"idleOffS":%d,)"
                R"("usbMv":%d,"btnMv":%d,"verMv":%d,"ble":%d,"volCap":%d,"gaugeResets":%d,)",
                _usb, _charging, _btn, _battPresence, _battV, _battPct, _state, (int)_idleOffInS,
                _usbMv, _btnMv, _verMv, _bleConnected, (int)_volCapPct, (int)_gaugeResets);
    String json = String(buf);
    json += R"("chrgRaw":)" + String(_chrgRaw) + R"(,"chrgToggles":)" + String(_chrgTogglesTotal) +
                R"(,"chrgUnstable":)" + String(chrgUnstable(millis())) + ",";
    json += R"("battS":)" + String(_battMs / 1000) + R"(,"maxIdleS":)" + String(_maxIdleS) +
                R"(,"usbChanges":)" + String(_usbChanges) + R"(,"battUsbMvMax":)" + String(_battUsbMvMax) +
                R"(,"idleLimS":)" + String(_idleOffS) + R"(,"standby":)" + String(_standby ? 1 : 0) +
                R"(,"standbyMin":)" + String(_standbyMin) + R"(,"standbys":)" + String(_standbyCount) +
                R"(,"standbyS":)" + String((_standbyTotalMs + (_standby ? millis() - _standbySinceMs : 0)) / 1000) +
                R"(,"sbStartPct":)" + String(_standbyStartPct, 1) + R"(,"sbStartV":)" + String(_standbyStartV, 3) +
                R"(,"ratePctH":{"awake":)" + String(_rateCount[0] ? _rateSum[0] / _rateCount[0] : 0.0, 2) +
                R"(,"awakeN":)" + String(_rateCount[0]) + R"(,"standby":)" + String(_rateCount[1] ? _rateSum[1] / _rateCount[1] : 0.0, 2) +
                R"(,"standbyN":)" + String(_rateCount[1]) + R"(},"act":{)";
    for (uint32_t i = 0; i < ACT_COUNT; i++)
        json += String(i ? "," : "") + "\"" + ACT_NAMES[i] + "\":" + String(_actCounts[i]);
    json += R"(},"lastAct":")" + String(_lastActSource >= 0 ? ACT_NAMES[_lastActSource] : "") + R"(",)";
    json += PanicButtonAnalog::instance().getDebugJSON();
    return includeBraces ? "{" + json + "}" : json;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Device info timestamp - changes when the status changes (triggers publishing)
uint32_t PanicButtonPower::getDeviceInfoTimestampMs(bool includeElemOnlineStatusChanges, bool includePollDataUpdates) const
{
    return _statusChangeMs;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Device type record: status attributes and actions
bool PanicButtonPower::getDeviceTypeRecord(DeviceTypeRecordDynamic& devTypeRec) const
{
    char infoJson[2400];
    snprintf(infoJson, sizeof(infoJson),
        R"~({"name":"PanicButton Power","desc":"Power button, USB, charging, battery and auto-off","manu":"Rob Dobson","type":"PanicButtonPower","clas":["PWR"],)~"
        R"~("resp":{"b":%u,"a":[)~"
            R"~({"n":"usb","t":"B","r":[0,1],"f":"b","o":"bool"},)~"
            R"~({"n":"charging","t":"B","r":[0,1],"f":"b","o":"bool"},)~"
            R"~({"n":"btn","t":"B","r":[0,1],"f":"b","o":"bool"},)~"
            R"~({"n":"batt","t":"B","r":[0,2],"f":"d","o":"uint8","desc":"0 unknown, 1 fitted, 2 none"},)~"
            R"~({"n":"state","t":"B","r":[0,3],"f":"d","o":"uint8","desc":"0 on, 1 low battery, 2 critical, 3 shutting down"},)~"
            R"~({"n":"battPct","t":"B","u":"%%","r":[0,100],"f":"d","o":"uint8"},)~"
            R"~({"n":"battV","t":"<H","u":"V","r":[0,5],"d":1000,"f":".3f","o":"float"},)~"
            R"~({"n":"idleOffS","t":"<H","u":"s","r":[0,65535],"f":"d","o":"uint16","desc":"Seconds to auto-off (65535: not counting)"},)~"
            R"~({"n":"usbMv","t":"<H","u":"mV","r":[0,3300],"f":"d","o":"uint16","vs":false},)~"
            R"~({"n":"btnMv","t":"<H","u":"mV","r":[0,3300],"f":"d","o":"uint16","vs":false},)~"
            R"~({"n":"verMv","t":"<H","u":"mV","r":[0,3300],"f":"d","o":"uint16","vs":false})~"
        R"~(]},)~"
        R"~("actions":[)~"
            R"~({"n":"powerOff","w":"01","desc":"Switch off"},)~"
            R"~({"n":"idleOffS","t":"<H","w":"02","r":[0,36000],"d":%u,"desc":"Auto-off on battery after this long idle (s, 0 never)"},)~"
            R"~({"n":"idleOffConnS","t":"<H","w":"03","r":[0,36000],"d":%u,"desc":"Auto-off with a BLE client connected (s, 0 never)"},)~"
            R"~({"n":"criticalOffS","t":"<H","w":"04","r":[0,36000],"d":%u,"desc":"Off this long after the battery is critical (s, 0 never)"},)~"
            R"~({"n":"standbyMin","t":"<H","w":"05","r":[0,10080],"d":%u,"desc":"Idle on battery: standby (woken by the button) for this long, then off (min, 0: off at once)"},)~"
            R"~({"n":"standbyTest","t":"<H","w":"06","r":[1,3600],"d":30,"desc":"Standby now for this long (s), even on USB: a test"})~"
        R"~(]})~",
        (unsigned)STATUS_LEN, (unsigned)_idleOffS, (unsigned)_idleOffConnS, (unsigned)_criticalOffS, (unsigned)_standbyMin);

    devTypeRec = DeviceTypeRecordDynamic(getConfiguredDeviceType().c_str(), "", "", "", "", STATUS_LEN, infoJson, nullptr);
    return true;
}
