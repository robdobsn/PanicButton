////////////////////////////////////////////////////////////////////////////////
//
// PanicButtonLight.cpp
//
////////////////////////////////////////////////////////////////////////////////

#include "PanicButtonLight.h"
#include <algorithm>
#include <math.h>
#include "RaftUtils.h"
#include "RaftJson.h"
#include "DeviceTypeRecordDynamic.h"
#include "PanicButtonAnalog.h"

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Constructor
PanicButtonLight::PanicButtonLight(const char* pDeviceClassName, const char* pConfigStr)
    : RaftDevice(pDeviceClassName, pConfigStr)
{
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Destructor
PanicButtonLight::~PanicButtonLight()
{
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Setup: config and the saved calibration
void PanicButtonLight::setup()
{
    RaftDevice::setup();
    _pubMs = std::clamp<uint32_t>((uint32_t)deviceConfig.getLong("pubMs", _pubMs), 10, 10000);
    _irDeltaMv = deviceConfig.getLong("irDeltaMv", _irDeltaMv);
    _keepAliveMs = std::max<uint32_t>(_pubMs, deviceConfig.getLong("keepAliveMs", _keepAliveMs));
    _smoothing = std::clamp<float>((float)deviceConfig.getDouble("smoothing", _smoothing), 0.05f, 1.0f);
    _defaultSpanMv = std::max<uint32_t>(10, deviceConfig.getLong("defaultSpanMv", _defaultSpanMv));
    _noiseMv = deviceConfig.getLong("noiseMv", _noiseMv);
    _baseRiseS = std::max<float>(0.1f, (float)deviceConfig.getDouble("baseRiseS", _baseRiseS));
    _minSpanMv = deviceConfig.getLong("minSpanMv", _minSpanMv);
    setThreshFromConfig("pressThresh", _pressThresh);
    setThreshFromConfig("releaseThresh", _releaseThresh);
    _checkAfterMs = deviceConfig.getLong("checkAfterMs", _checkAfterMs);
    std::vector<int> falls;
    if (deviceConfig.getArrayInts("fallsWhenPressed", falls) && (falls.size() == NUM_IR))
        for (uint32_t c = 0; c < NUM_IR; c++)
            _fallsWhenPressed[c] = falls[c] != 0;
    loadSettings();
    formStatus(_status);
    _statusChangeMs = millis();
    _setupMs = millis();
    LOG_I(MODULE_PREFIX, "setup pubMs %d smoothing %.2f press %d,%d,%d release %d,%d,%d fallsWhenPressed %d,%d,%d calibrated %d range IR1 %d-%d IR2 %d-%d IR3 %d-%d",
                (int)_pubMs, _smoothing, _pressThresh[0], _pressThresh[1], _pressThresh[2],
                _releaseThresh[0], _releaseThresh[1], _releaseThresh[2], _fallsWhenPressed[0], _fallsWhenPressed[1],
                _fallsWhenPressed[2], _calibrated,
                _rangeMinMv[0], _rangeMaxMv[0], _rangeMinMv[1], _rangeMaxMv[1], _rangeMinMv[2], _rangeMaxMv[2]);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief A threshold from the config: one number for every sensor, or an array with one per sensor
void PanicButtonLight::setThreshFromConfig(const char* pKey, uint8_t* pThresh)
{
    std::vector<int> vals;
    if (deviceConfig.getArrayInts(pKey, vals) && (vals.size() == NUM_IR))
    {
        for (uint32_t c = 0; c < NUM_IR; c++)
            pThresh[c] = std::clamp(vals[c], 0, 100);
        return;
    }
    int val = deviceConfig.getLong(pKey, -1);
    if (val >= 0)
        for (uint32_t c = 0; c < NUM_IR; c++)
            pThresh[c] = std::min(val, 100);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Loop: new readings from the scanner, then publish (at once for a press or release)
void PanicButtonLight::loop()
{
    update();
    uint32_t nowMs = millis();
    if (_pendingPublish || Raft::isTimeout(nowMs, _lastPubMs, _pubMs))
        publish(nowMs);
    if (!_checked && _haveReadings && (_checkAfterMs > 0) && Raft::isTimeout(nowMs, _setupMs, _checkAfterMs))
        checkSensors();
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Log what each sensor reads with (presumably) no finger near, once, so a board can be checked from its log:
///        on v0.1 IR1 and IR2 read 1300-1800 mV reflected with no finger (emitter light reaching the receiver directly)
void PanicButtonLight::checkSensors()
{
    _checked = true;
    PanicButtonAnalog::Snapshot snap;
    if (!PanicButtonAnalog::instance().getSnapshot(snap))
        return;
    static const char* const WHERE[NUM_IR] = {"IR1 (underside, left rear)", "IR2 (underside, right rear)", "IR3 (top, centre)"};
    for (uint32_t c = 0; c < NUM_IR; c++)
    {
        if (!PanicButtonAnalog::instance().isIrEnabled(c))
        {
            LOG_I(MODULE_PREFIX, "check %s off (irChannels in the analog config): not read, emitter never pulsed", WHERE[c]);
            continue;
        }
        int reflected = (int)snap.irLitMv[c] - (int)snap.irDarkMv[c];
        const char* pNote = "";
        if (snap.irDarkMv[c] > 3000)
            pNote = " - receiver saturated with the emitter off: too much light on it (sun, a lamp, or the LEDs)";
        else if (snap.irLitMv[c] > 3000)
            pNote = " - receiver saturated with the emitter on: the target reflects too much (IR3: the button's disc), so a "
                        "press barely changes it. Lower the emitter's duty until this reads 1000-2000 mV: the emitterDuty "
                        "action (sensor, %), or emitterDutyPct in the analog config";
        else if (reflected < (int)_noiseMv)
            pNote = (c == 2) ? " - nothing reflected: either no emitter light reaches this receiver directly (good) or the "
                        "emitter isn't lighting (IR3's may be fitted reversed) - hold a thumb over it and watch ir2"
                        : " - nothing reflected: hold a finger over it and check the reading rises";
        LOG_I(MODULE_PREFIX, "check %s dark %d lit %d reflected %d mV (emitter duty %d%%)%s", WHERE[c], snap.irDarkMv[c],
                    snap.irLitMv[c], reflected, PanicButtonAnalog::instance().getEmitterDuty(c), pNote);
    }
    uint16_t ambMv = snap.mv[PanicButtonAnalog::CH_AMBIENT];
    LOG_I(MODULE_PREFIX, "check ambient (top, USB edge) %d mV%s", ambMv,
                (ambMv == 0) ? " - reads 0: the sensor isn't fitted, or it's dark (indoors it should read a few hundred mV)" : "");
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief New readings (once per scan cycle that read the IR channels)
void PanicButtonLight::update()
{
    PanicButtonAnalog::Snapshot snap;
    if (!PanicButtonAnalog::instance().getSnapshot(snap) || (snap.irCycles == _lastIrCycles))
        return;
    _lastIrCycles = snap.irCycles;
    uint32_t nowMs = millis();
    float dtS = _haveReadings ? (nowMs - _lastUpdateMs) / 1000.0f : 0;
    _lastUpdateMs = nowMs;
    float riseAlpha = std::min(1.0f, dtS / _baseRiseS);
    float smoothing = (_smoothing >= 1.0f) ? 1.0f : 1.0f - powf(1.0f - _smoothing, std::clamp(dtS / 0.02f, 0.25f, 50.0f));
    _ambMv = snap.mv[PanicButtonAnalog::CH_AMBIENT];
    _near = snap.irNear;
    for (uint32_t c = 0; c < NUM_IR; c++)
    {
        // A channel that is off reads 0 and is never pressed
        if (!PanicButtonAnalog::instance().isIrEnabled(c))
        {
            _irSmooth[c] = _baseMv[c] = 0;
            _ir[c] = _prox[c] = 0;
            if (_pressedMask & (1 << c))
            {
                _pressedMask &= ~(1 << c);
                _pendingPublish = true;
            }
            continue;
        }

        // Reflected IR: lit minus the background, smoothed
        float ir = (float)std::max<int>(0, (int)snap.irLitMv[c] - (int)snap.irDarkMv[c]);
        _irSmooth[c] = _haveReadings ? (smoothing * ir + (1 - smoothing) * _irSmooth[c]) : ir;
        _ir[c] = (uint16_t)lroundf(_irSmooth[c]);
        _dark[c] = snap.irDarkMv[c];

        // No-finger level: follows a move away from pressed (a drop; a rise for a channel that falls when pressed)
        // at once, a move towards pressed slowly and not while pressed
        bool wasPressed = _pressedMask & (1 << c);
        bool awayFromPressed = _fallsWhenPressed[c] ? (_irSmooth[c] > _baseMv[c]) : (_irSmooth[c] < _baseMv[c]);
        if (!_haveReadings || awayFromPressed)
            _baseMv[c] = _irSmooth[c];
        else if (!wasPressed)
            _baseMv[c] += (_irSmooth[c] - _baseMv[c]) * riseAlpha;

        // Calibrating: track the range
        if (_autoRange)
        {
            _trackMinMv[c] = std::min(_trackMinMv[c], _ir[c]);
            _trackMaxMv[c] = std::max(_trackMaxMv[c], _ir[c]);
        }

        // Proximity, and pressed with hysteresis
        _prox[c] = normalise(c, _ir[c]);
        bool pressed = wasPressed ? (_prox[c] >= _releaseThresh[c]) : (_prox[c] > _pressThresh[c]);
        if (pressed != wasPressed)
        {
            _pressedMask ^= (1 << c);
            if (pressed)
                _pressCount[c]++;
            _pendingPublish = true;
        }
    }
    _haveReadings = true;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Reflected IR to 0-100: calibrating, over the range seen so far; otherwise from the no-finger level
///        towards pressed (up, or down for a channel that falls when pressed) by the calibrated span (or the
///        default one)
uint8_t PanicButtonLight::normalise(uint32_t chan, uint16_t irMv) const
{
    bool falls = _fallsWhenPressed[chan];
    if (_autoRange && (_trackMaxMv[chan] >= _trackMinMv[chan] + _minSpanMv))
    {
        int span = _trackMaxMv[chan] - _trackMinMv[chan];
        int from = falls ? ((int)_trackMaxMv[chan] - (int)irMv) : ((int)irMv - (int)_trackMinMv[chan]);
        return (uint8_t)std::clamp(from * 100 / span, 0, 100);
    }
    int span = _defaultSpanMv;
    if (_calibrated && (_rangeMaxMv[chan] >= _rangeMinMv[chan] + _minSpanMv))
        span = _rangeMaxMv[chan] - _rangeMinMv[chan];
    if (span <= 0)
        return 0;
    int base = lroundf(_baseMv[chan]);
    int towardsPressed = (falls ? (base - (int)irMv) : ((int)irMv - base)) - (int)_noiseMv;
    return (uint8_t)std::clamp(towardsPressed * 100 / span, 0, 100);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Publish: the status for devjson/devbin and to the subscriber (scripts and other firmware)
void PanicButtonLight::publish(uint32_t nowMs)
{
    _lastPubMs = nowMs;
    bool pressChange = _pendingPublish;
    _pendingPublish = false;
    if (!_haveReadings)
        return;
    std::vector<uint8_t> status;
    formStatus(status);
    if ((status == _status) || !(pressChange || significantChange(nowMs)))
        return;
    _status.swap(status);
    _lastSentMs = nowMs;
    for (uint32_t c = 0; c < NUM_IR; c++)
    {
        _sentIr[c] = _ir[c];
    }
    _sentAmb = _ambMv;
    _statusChangeMs = nowMs;
    if (_dataChangeCB)
    {
        // As a bus device's poll result: a big-endian timestamp (POLL_RESULT_RESOLUTION_US units) then the data
        std::vector<uint8_t> data;
        uint16_t timeVal = (uint16_t)((nowMs * 1000ULL / DevicePollingInfo::POLL_RESULT_RESOLUTION_US) & 0xffff);
        data.push_back(timeVal >> 8);
        data.push_back(timeVal & 0xff);
        data.insert(data.end(), _status.begin(), _status.end());
        _dataChangeCB(getDeviceTypeIndex(), std::move(data), _pDataChangeCBInfo);
    }
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Whether the readings have changed enough to report (keeps the data rate down when nothing is happening:
///        the mV readings jitter by a few mV all the time)
bool PanicButtonLight::significantChange(uint32_t nowMs) const
{
    // Status layout: ir 0-5, prox 6-8, pressed 9, amb 10-11
    if (Raft::isTimeout(nowMs, _lastSentMs, _keepAliveMs) || (_status.size() != STATUS_LEN))
        return true;
    if (_pressedMask != _status[9])
        return true;
    for (uint32_t c = 0; c < NUM_IR; c++)
    {
        if (_prox[c] != _status[6 + c])
            return true;
        if (abs((int)_ir[c] - (int)_sentIr[c]) >= _irDeltaMv)
            return true;
    }
    return abs((int)_ambMv - (int)_sentAmb) >= _irDeltaMv;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Subscriber for the device's data (DeviceManager installs one dispatcher and shares it)
void PanicButtonLight::registerForDeviceData(RaftDeviceDataChangeCB dataChangeCB, uint32_t minTimeBetweenReportsMs,
            const void* pCallbackInfo)
{
    _dataChangeCB = dataChangeCB;
    _pDataChangeCBInfo = pCallbackInfo;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Binary command (an action): opcode then values
RaftRetCode PanicButtonLight::sendCmdBinary(uint32_t formatCode, const uint8_t* pData, uint32_t dataLen)
{
    if (!pData || (dataLen == 0))
        return RAFT_INVALID_DATA;
    switch (pData[0])
    {
        case CMD_PRESS_THRESH:
            if (dataLen < 2) return RAFT_INVALID_DATA;
            for (uint32_t c = 0; c < NUM_IR; c++)
                _pressThresh[c] = std::min<uint8_t>(pData[1], 100);
            saveSettings();
            break;
        case CMD_RELEASE_THRESH:
            if (dataLen < 2) return RAFT_INVALID_DATA;
            for (uint32_t c = 0; c < NUM_IR; c++)
                _releaseThresh[c] = std::min<uint8_t>(pData[1], 100);
            saveSettings();
            break;
        case CMD_PRESS_THRESH_CH:
            if ((dataLen < 3) || (pData[1] < 1) || (pData[1] > NUM_IR)) return RAFT_INVALID_DATA;
            _pressThresh[pData[1] - 1] = std::min<uint8_t>(pData[2], 100);
            saveSettings();
            break;
        case CMD_RELEASE_THRESH_CH:
            if ((dataLen < 3) || (pData[1] < 1) || (pData[1] > NUM_IR)) return RAFT_INVALID_DATA;
            _releaseThresh[pData[1] - 1] = std::min<uint8_t>(pData[2], 100);
            saveSettings();
            break;
        case CMD_AUTO_RANGE:
            for (uint32_t c = 0; c < NUM_IR; c++)
            {
                _trackMinMv[c] = 0xffff;
                _trackMaxMv[c] = 0;
            }
            _autoRange = true;
            LOG_I(MODULE_PREFIX, "calibrating: move a finger from far to touching over each sensor, then lockRange");
            break;
        case CMD_LOCK_RANGE:
            if (!_autoRange)
                return RAFT_INVALID_OPERATION;
            for (uint32_t c = 0; c < NUM_IR; c++)
            {
                if (_trackMaxMv[c] < _trackMinMv[c] + _minSpanMv)
                    continue;       // too little seen on this channel: its range is kept
                _rangeMinMv[c] = _trackMinMv[c];
                _rangeMaxMv[c] = _trackMaxMv[c];
            }
            _autoRange = false;
            _calibrated = true;
            saveSettings();
            LOG_I(MODULE_PREFIX, "calibrated: IR1 %d-%d IR2 %d-%d IR3 %d-%d mV", _rangeMinMv[0], _rangeMaxMv[0],
                        _rangeMinMv[1], _rangeMaxMv[1], _rangeMinMv[2], _rangeMaxMv[2]);
            break;
        case CMD_CLEAR_RANGE:
            _autoRange = false;
            _calibrated = false;
            for (uint32_t c = 0; c < NUM_IR; c++)
                _rangeMinMv[c] = _rangeMaxMv[c] = 0;
            saveSettings();
            break;
        case CMD_RATE:
            if (dataLen < 3) return RAFT_INVALID_DATA;
            _pubMs = std::clamp<uint32_t>((uint32_t)(pData[1] | (pData[2] << 8)), 10, 10000);
            break;
        case CMD_EMITTER_DUTY:
            if ((dataLen < 3) || (pData[1] < 1) || (pData[1] > NUM_IR)) return RAFT_INVALID_DATA;
            if (!PanicButtonAnalog::instance().setEmitterDuty(pData[1] - 1, pData[2]))
                return RAFT_INVALID_OPERATION;
            break;
        default:
            return RAFT_INVALID_OPERATION;
    }
    return RAFT_OK;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Saved settings: thresholds and the calibrated ranges
void PanicButtonLight::loadSettings()
{
    // Thresholds: saved as arrays (an older save had one number for all). getArrayInts appends to the vector,
    // so it is cleared before each read: without that the second read saw 6 values, fell through to getLong on
    // an array (0) and loaded release thresholds of 0, so a press never released (pressed 7 after a calibration)
    std::vector<int> vals;
    int arrayLen = 0;
    if (_savedSettings.getArrayInts("press", vals) && (vals.size() == NUM_IR))
        for (uint32_t c = 0; c < NUM_IR; c++) _pressThresh[c] = std::clamp(vals[c], 0, 100);
    else if (_savedSettings.getType("press", arrayLen) == RaftJsonIF::RAFT_JSON_NUMBER)
        for (uint32_t c = 0; c < NUM_IR; c++) _pressThresh[c] = std::min<long>(_savedSettings.getLong("press", _pressThresh[c]), 100);
    vals.clear();
    if (_savedSettings.getArrayInts("release", vals) && (vals.size() == NUM_IR))
        for (uint32_t c = 0; c < NUM_IR; c++) _releaseThresh[c] = std::clamp(vals[c], 0, 100);
    else if (_savedSettings.getType("release", arrayLen) == RaftJsonIF::RAFT_JSON_NUMBER)
        for (uint32_t c = 0; c < NUM_IR; c++) _releaseThresh[c] = std::min<long>(_savedSettings.getLong("release", _releaseThresh[c]), 100);
    _calibrated = _savedSettings.getBool("cal", false);
    for (uint32_t c = 0; c < NUM_IR; c++)
    {
        _rangeMinMv[c] = _savedSettings.getLong(("min[" + String(c) + "]").c_str(), 0);
        _rangeMaxMv[c] = _savedSettings.getLong(("max[" + String(c) + "]").c_str(), 0);
    }
}

void PanicButtonLight::saveSettings()
{
    char json[200];
    snprintf(json, sizeof(json), R"({"press":[%d,%d,%d],"release":[%d,%d,%d],"cal":%d,"min":[%d,%d,%d],"max":[%d,%d,%d]})",
                _pressThresh[0], _pressThresh[1], _pressThresh[2], _releaseThresh[0], _releaseThresh[1], _releaseThresh[2],
                _calibrated ? 1 : 0, _rangeMinMv[0], _rangeMinMv[1], _rangeMinMv[2],
                _rangeMaxMv[0], _rangeMaxMv[1], _rangeMaxMv[2]);
    if (!_savedSettings.setJsonDoc(json))
        LOG_W(MODULE_PREFIX, "saveSettings failed");
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Named values (as the attributes): ir0-2, prox0-2, pressed0-2 (one sensor's flag), amb0; also near (the
///        digital IR outputs) and presses / presses0-2 (counts since restart)
double PanicButtonLight::getNamedValue(const char* pParam, bool& isFresh) const
{
    isFresh = _haveReadings;
    String param(pParam ? pParam : "");
    if (param.equalsIgnoreCase("amb0") || param.equalsIgnoreCase("amb")) return _ambMv;
    if (param.equalsIgnoreCase("near")) return _near;
    if (param.equalsIgnoreCase("pressed")) return _pressedMask;     // all sensors' flags (bit 0 IR1), as the attribute
    char last = param.length() ? param[param.length() - 1] : 0;
    uint32_t c = (last >= '0') && (last <= '2') ? (last - '0') : NUM_IR;
    String base = param.substring(0, param.length() - 1);
    if (c < NUM_IR)
    {
        if (base.equalsIgnoreCase("ir")) return _ir[c];
        if (base.equalsIgnoreCase("prox")) return _prox[c];
        if (base.equalsIgnoreCase("pressed")) return (_pressedMask >> c) & 1;
        if (base.equalsIgnoreCase("presses")) return _pressCount[c];
    }
    if (param.equalsIgnoreCase("presses")) return _pressCount[0] + _pressCount[1] + _pressCount[2];
    isFresh = false;
    return 0;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Form the status bytes (layout matches resp in getDeviceTypeRecord):
///        ir0-2 (<H), prox0-2 (B), pressed (bit per channel), amb0 (<H): 12 bytes.
void PanicButtonLight::formStatus(std::vector<uint8_t>& status) const
{
    status.clear();
    status.reserve(STATUS_LEN);
    auto push16 = [&status](uint16_t v) { status.push_back(v & 0xff); status.push_back(v >> 8); };
    for (uint32_t c = 0; c < NUM_IR; c++)
        push16(_ir[c]);
    for (uint32_t c = 0; c < NUM_IR; c++)
        status.push_back(_prox[c]);
    status.push_back(_pressedMask);
    push16(_ambMv);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Status JSON (as other direct-connect devices: hex of timestamp + status)
String PanicButtonLight::getStatusJSON() const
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
std::vector<uint8_t> PanicButtonLight::getStatusBinary() const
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
String PanicButtonLight::getDebugJSON(bool includeBraces) const
{
    char buf[360];
    snprintf(buf, sizeof(buf), R"("ir":[%d,%d,%d],"base":[%d,%d,%d],"dark":[%d,%d,%d],"prox":[%d,%d,%d],"pressed":%d,"near":%d,"amb":%d,)"
                R"("cal":%d,"auto":%d,"range":[[%d,%d],[%d,%d],[%d,%d]],"falls":%d,"sub":%d)",
                _ir[0], _ir[1], _ir[2], (int)lroundf(_baseMv[0]), (int)lroundf(_baseMv[1]), (int)lroundf(_baseMv[2]), _dark[0], _dark[1], _dark[2], _prox[0], _prox[1], _prox[2], _pressedMask, _near,
                _ambMv, _calibrated, _autoRange, _rangeMinMv[0], _rangeMaxMv[0], _rangeMinMv[1], _rangeMaxMv[1],
                _rangeMinMv[2], _rangeMaxMv[2], (_fallsWhenPressed[0] ? 1 : 0) | (_fallsWhenPressed[1] ? 2 : 0) | (_fallsWhenPressed[2] ? 4 : 0),
                _dataChangeCB ? 1 : 0);
    return includeBraces ? "{" + String(buf) + "}" : String(buf);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Device info timestamp - changes when the status changes (triggers publishing)
uint32_t PanicButtonLight::getDeviceInfoTimestampMs(bool includeElemOnlineStatusChanges, bool includePollDataUpdates) const
{
    return _statusChangeMs;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Device type record: status attributes and actions
bool PanicButtonLight::getDeviceTypeRecord(DeviceTypeRecordDynamic& devTypeRec) const
{
    char infoJson[3200];
    int len = snprintf(infoJson, sizeof(infoJson),
        R"~({"name":"PanicButton Light","desc":"IR finger sensors and ambient light","manu":"Rob Dobson","type":"PanicButtonLight","clas":["PROX","LGHT"],)~"
        R"~("resp":{"b":%u,"a":[)~"
            R"~({"n":"ir0","t":"<H","u":"mV","r":[0,3300],"f":"d","o":"uint16","vg":"ir","desc":"Reflected IR, IR1 (underside, left rear)"},)~"
            R"~({"n":"ir1","t":"<H","u":"mV","r":[0,3300],"f":"d","o":"uint16","vg":"ir","desc":"Reflected IR, IR2 (underside, right rear)"},)~"
            R"~({"n":"ir2","t":"<H","u":"mV","r":[0,3300],"f":"d","o":"uint16","vg":"ir","desc":"Reflected IR, IR3 (top centre)"},)~"
            R"~({"n":"prox0","t":"B","u":"%%","r":[0,100],"f":"d","o":"uint8","vg":"prox","desc":"How close a finger is to IR1 (0-100)"},)~"
            R"~({"n":"prox1","t":"B","u":"%%","r":[0,100],"f":"d","o":"uint8","vg":"prox","desc":"How close a finger is to IR2 (0-100)"},)~"
            R"~({"n":"prox2","t":"B","u":"%%","r":[0,100],"f":"d","o":"uint8","vg":"prox","desc":"How far the thumb button over IR3 is pressed (0-100)"},)~"
            R"~({"n":"pressed","t":"B","r":[0,7],"f":"d","o":"uint8","vs":false,"desc":"Pressed, a bit per sensor (bit 0 IR1)"},)~"
            R"~({"n":"amb0","t":"<H","u":"mV","r":[0,3300],"f":"d","o":"uint16","desc":"Ambient light"})~"
        R"~(]},)~"
        R"~("actions":[)~"
            R"~({"n":"pressThresh","t":"B","w":"01","r":[0,100],"d":%u,"desc":"Pressed above this (%%, every sensor)"},)~"
            R"~({"n":"releaseThresh","t":"B","w":"02","r":[0,100],"d":%u,"desc":"Released below this (%%, every sensor)"},)~"
            R"~({"n":"pressThreshCh","t":"BB","w":"08","r":[0,100],"desc":"One sensor's press threshold: sensor (1-3), then %%"},)~"
            R"~({"n":"releaseThreshCh","t":"BB","w":"09","r":[0,100],"desc":"One sensor's release threshold: sensor (1-3), then %%"},)~"
            R"~({"n":"autoRange","w":"03","desc":"Calibrate: move a finger from far to touching over each sensor"},)~"
            R"~({"n":"lockRange","w":"04","desc":"Finish calibrating and save"},)~"
            R"~({"n":"clearRange","w":"05","desc":"Forget the calibration"},)~"
            R"~({"n":"rate","t":"<H","w":"06","r":[10,10000],"d":%u,"desc":"Report interval (ms)"},)~"
            R"~({"n":"emitterDuty","t":"BB","w":"07","r":[1,100],"desc":"Emitter brightness while pulsed: sensor (1-3), then duty %% (1-100; lower it if the receiver saturates)"})~"
        R"~(]})~",
        (unsigned)STATUS_LEN, (unsigned)_pressThresh[0], (unsigned)_releaseThresh[0], (unsigned)_pubMs);
    if ((len < 0) || (len >= (int)sizeof(infoJson)))
    {
        LOG_E(MODULE_PREFIX, "getDeviceTypeRecord record too long (%d)", len);
        return false;
    }

    devTypeRec = DeviceTypeRecordDynamic(getConfiguredDeviceType().c_str(), "", "", "", "", STATUS_LEN, infoJson, nullptr);
    return true;
}
