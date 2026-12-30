////////////////////////////////////////////////////////////////////////////////
//
// PanicButtonLEDs.cpp
//
////////////////////////////////////////////////////////////////////////////////

#include "PanicButtonLEDs.h"
#include <algorithm>
#include "RaftUtils.h"
#include "RaftJson.h"
#include "DeviceManager.h"
#include "DeviceTypeRecordDynamic.h"
#include "LEDPatternStatus.h"
#include "PanicButtonLEDPatterns.h"
#include "driver/gpio.h"

// Pattern names (as registered with LEDPixels) and action names (the ring/centre/side map keys), by pattern id
static const char* const PATTERN_KEYS[PanicButtonLEDs::PAT_COUNT] = {
    "off", "rainbow", "spin", "breathe", "tilt", "ir1", "ir2", "sound", "battery", "flash", "ir3", "alternate", "beat", "pulse"
};

// Power states shown on the side LED
enum SideStatus { SIDE_ON_BATTERY = 0, SIDE_USB_CHARGED, SIDE_USB_CHARGING, SIDE_LOW_BATT, SIDE_CRITICAL, SIDE_USB_NO_BATT };

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Constructor
PanicButtonLEDs::PanicButtonLEDs(const char* pDeviceClassName, const char* pConfigStr)
    : RaftDevice(pDeviceClassName, pConfigStr)
{
    _namedValues._pOwner = this;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Destructor
PanicButtonLEDs::~PanicButtonLEDs()
{
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Setup: patterns, LEDs (strips and segments from the config), saved settings
void PanicButtonLEDs::setup()
{
    RaftDevice::setup();
    _powerDevice = deviceConfig.getString("power", _powerDevice.c_str());
    _lightDevice = deviceConfig.getString("light", _lightDevice.c_str());
    _micDevice = deviceConfig.getString("mic", _micDevice.c_str());
    _imuDevice = deviceConfig.getString("imu", _imuDevice.c_str());
    _pubMs = std::clamp<uint32_t>((uint32_t)deviceConfig.getLong("pubMs", _pubMs), 20, 10000);
    _brightnessPct = std::min<uint32_t>(100, deviceConfig.getLong("brightnessPct", _brightnessPct));
    _patColour = Raft::getRGBFromHex(deviceConfig.getString("colour", "0080ff")).toUint();
    _brightnessPct = std::min<uint32_t>(100, _savedSettings.getLong("brightness", _brightnessPct));

    // LED rail: off until something on it is lit
    _railPin = deviceConfig.getInt("railPin", -1);
    _railOnLvl = deviceConfig.getBool("railOnLvl", true);
    _railSettleMs = std::clamp<uint32_t>((uint32_t)deviceConfig.getLong("railSettleMs", _railSettleMs), 1, 500);
    _railOffDelayMs = deviceConfig.getLong("railOffDelayMs", _railOffDelayMs);
    _railFromPixel = deviceConfig.getLong("railFromPixel", _railFromPixel);
    if (_railPin >= 0)
    {
        gpio_reset_pin((gpio_num_t)_railPin);
        gpio_set_direction((gpio_num_t)_railPin, GPIO_MODE_OUTPUT);
        gpio_set_level((gpio_num_t)_railPin, _railOnLvl ? 0 : 1);
    }

    // Patterns (before setup, so a segment's initial pattern resolves)
    _ledPixels.addPattern("Breathe", &LEDPatternStatus::create);
    _ledPixels.addPattern("Rainbow", &PanicButtonLEDPatterns::Rainbow::create);
    _ledPixels.addPattern("Spin", &PanicButtonLEDPatterns::Spin::create);
    _ledPixels.addPattern("Flash", &PanicButtonLEDPatterns::Flash::create);
    _ledPixels.addPattern("Gauge", &PanicButtonLEDPatterns::Gauge::create);
    _ledPixels.addPattern("Tilt", &PanicButtonLEDPatterns::Tilt::create);
    _ledPixels.addPattern("Alternate", &PanicButtonLEDPatterns::Alternate::create);
    _ledPixels.addPattern("Beat", &PanicButtonLEDPatterns::Beat::create);
    _ledPixels.setDefaultNamedValueProvider(&_namedValues);
    _ledPixels.setShowCB([this](uint32_t stripIdx, bool postShow, std::vector<LEDPixel>& pixels) {
        onShow(postShow, pixels);
    });
    bool rslt = _ledPixels.setup(deviceConfig);
    _segRing = _ledPixels.getSegmentIdx("ring");
    _segCentre = _ledPixels.getSegmentIdx("centre");
    _segSide = _ledPixels.getSegmentIdx("side");
    _segPress = (_segRing >= 0) ? _segRing : _ledPixels.getSegmentIdx("words");
    _ledPixels.clear(true);

    // Segment names (in config order, which is LEDPixels' index order) and per-segment pattern state
    std::vector<String> segElems;
    deviceConfig.getArrayElems("segments", segElems);
    _monoPixel.assign(_ledPixels.getNumPixels(), false);
    for (auto& elem : segElems)
    {
        RaftJson seg(elem);
        _segNames.push_back(seg.getString("name", ""));
        if (seg.getBool("mono", false))
        {
            uint32_t start = seg.getLong("start", 0), num = seg.getLong("num", 0);
            for (uint32_t i = start; (i < start + num) && (i < _monoPixel.size()); i++)
                _monoPixel[i] = _monoAny = true;
        }
    }
    _segNames.resize(_ledPixels.getNumSegments());
    _segPat.assign(_ledPixels.getNumSegments(), PAT_NONE);

    // Start-up patterns (config "startRing": a pattern name on the ring; "start": {"<segment>": "<pattern>", ...})
    String startRing = deviceConfig.getString("startRing", "");
    int startRingId = patternIdFromName(startRing);
    if (startRingId > 0)
        setSegPat(_segRing, startRingId);
    std::vector<String> startKeys;
    if (deviceConfig.getKeys("start", startKeys))
    {
        for (auto& key : startKeys)
        {
            int patId = patternIdFromName(deviceConfig.getString(("start/" + key).c_str(), ""));
            if (patId > 0)
                setSegPat(_ledPixels.getSegmentIdx(key), patId);
        }
    }

    formStatus(_status);
    _statusChangeMs = millis();
    uint32_t monoCount = 0;
    for (bool m : _monoPixel)
        monoCount += m ? 1 : 0;
    LOG_I(MODULE_PREFIX, "setup %s pixels %d (%d white-only) segments ring %d centre %d side %d brightness %d%% rail pin %d from pixel %d "
                "settle %dms offDelay %dms",
                rslt ? "OK" : "FAILED", (int)_ledPixels.getNumPixels(), (int)monoCount, (int)_segRing, (int)_segCentre, (int)_segSide,
                _brightnessPct, _railPin, (int)_railFromPixel, (int)_railSettleMs, (int)_railOffDelayMs);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Loop: queued commands, power indications, patterns, status
void PanicButtonLEDs::loop()
{
    // Commands (from any task) applied here, on the task that runs the patterns
    std::vector<std::vector<uint8_t>> cmds;
    {
        std::lock_guard<std::mutex> lock(_cmdMutex);
        cmds.swap(_cmdQueue);
    }
    for (const auto& cmd : cmds)
        applyCommand(cmd);
    std::vector<String> jsonCmds;
    {
        std::lock_guard<std::mutex> lock(_cmdMutex);
        jsonCmds.swap(_jsonQueue);
    }
    for (const auto& cmd : jsonCmds)
        applyJsonCommand(cmd);

    uint32_t nowMs = millis();
    checkPower(nowMs);
    _ledPixels.loop();
    checkRail(nowMs);

    // One frame for everything the commands and the rail changed this pass. The driver drops a frame if the previous
    // one is still going out when its wait runs out (a 14-pixel frame with a 300us reset outlasts it), so a dropped
    // frame stays pending and goes next pass
    if (_showPending)
    {
        if (_ledPixels.show())
            _showPending = false;
        else
            _showFails++;
    }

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
/// @brief Binary command (an action): queued for loop()
RaftRetCode PanicButtonLEDs::sendCmdBinary(uint32_t formatCode, const uint8_t* pData, uint32_t dataLen)
{
    if (!pData || (dataLen == 0))
        return RAFT_INVALID_DATA;
    static const uint8_t MIN_LEN[] = {0, 2, 1, 4, 5, 2, 2, 2, 4, 3, 5};
    uint8_t op = pData[0];
    if ((op == 0) || (op >= sizeof(MIN_LEN)))
        return RAFT_INVALID_OPERATION;
    if (dataLen < MIN_LEN[op])
        return RAFT_INVALID_DATA;
    std::lock_guard<std::mutex> lock(_cmdMutex);
    if (_cmdQueue.size() >= CMD_QUEUE_MAX)
        return RAFT_BUSY;
    _cmdQueue.emplace_back(pData, pData + dataLen);
    return RAFT_OK;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief JSON command (queued for loop()): {"seg":"<name>","pattern":"<Name>","params":{...}} starts a pattern
///        with parameters, {"seg":"<name>","rgb":"rrggbb"} sets a colour, {"seg":"<name>","off":1} stops it
RaftRetCode PanicButtonLEDs::sendCmdJSON(const char* jsonCmd)
{
    if (!jsonCmd)
        return RAFT_INVALID_DATA;
    RaftJson cmd(jsonCmd, false);
    String seg = cmd.getString("seg", "");
    if ((seg.length() == 0) || (_ledPixels.getSegmentIdx(seg) < 0))
        return RAFT_INVALID_DATA;
    std::lock_guard<std::mutex> lock(_cmdMutex);
    if (_jsonQueue.size() >= CMD_QUEUE_MAX)
        return RAFT_BUSY;
    _jsonQueue.push_back(String(jsonCmd));
    return RAFT_OK;
}

bool PanicButtonLEDs::segPattern(const char* pSegName, const char* pPatternName, const char* pParamsJson)
{
    String cmd = String(R"({"seg":")") + pSegName + R"(","pattern":")" + pPatternName + R"(","params":)" +
                ((pParamsJson && pParamsJson[0]) ? pParamsJson : "{}") + "}";
    return sendCmdJSON(cmd.c_str()) == RAFT_OK;
}

bool PanicButtonLEDs::segColour(const char* pSegName, uint32_t rgb)
{
    char buf[80];
    snprintf(buf, sizeof(buf), R"({"seg":"%s","rgb":"%06x"})", pSegName, (unsigned)(rgb & 0xffffff));
    return sendCmdJSON(buf) == RAFT_OK;
}

bool PanicButtonLEDs::segOff(const char* pSegName)
{
    char buf[60];
    snprintf(buf, sizeof(buf), R"({"seg":"%s","off":1})", pSegName);
    return sendCmdJSON(buf) == RAFT_OK;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Apply a JSON command (main task)
void PanicButtonLEDs::applyJsonCommand(const String& cmdStr)
{
    if (_shutdown)
        return;
    RaftJson cmd(cmdStr);
    int32_t segIdx = _ledPixels.getSegmentIdx(cmd.getString("seg", ""));
    if (segIdx < 0)
        return;
    if (cmd.getBool("off", false))
    {
        setSegPat(segIdx, PAT_NONE);
        return;
    }
    String rgb = cmd.getString("rgb", "");
    if (rgb.length() > 0)
    {
        if ((uint32_t)segIdx < _segPat.size())
            _segPat[segIdx] = PAT_NONE;
        setSegmentRGB(segIdx, Raft::getRGBFromHex(rgb).toUint());
        _showPending = true;
        return;
    }
    String pattern = cmd.getString("pattern", "");
    if (pattern.length() == 0)
        return;
    String params = cmd.getString("params", "{}");
    if ((uint32_t)segIdx < _segPat.size())
    {
        int patId = patternIdFromName(pattern);
        _segPat[segIdx] = (patId > 0) ? patId : PAT_NONE;
    }
    if ((segIdx == _segPress) && _pressShowing)
        return;
    _ledPixels.stopPattern(segIdx, true);
    _ledPixels.setPattern(segIdx, pattern, params.c_str());
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Pattern id from an action key ("flash") or a registered pattern name ("Flash"); -1 if unknown
int PanicButtonLEDs::patternIdFromName(const String& name)
{
    for (uint8_t id = 0; id < PAT_COUNT; id++)
        if (name.equalsIgnoreCase(PATTERN_KEYS[id]))
            return id;
    if (name.equalsIgnoreCase("Gauge"))
        return PAT_IR1;
    return -1;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Set the pattern on a segment (keeping the ring/centre/side state in step) and start it
void PanicButtonLEDs::setSegPat(int32_t segIdx, uint8_t patId)
{
    if (segIdx < 0)
        return;
    if ((uint32_t)segIdx < _segPat.size())
        _segPat[segIdx] = patId;
    if (segIdx == _segRing)
        _ringPat = patId;
    else if (segIdx == _segCentre)
        _centrePat = patId;
    else if (segIdx == _segSide)
    {
        _sidePat = patId;
        _sideStatusCode = -1;
        if (patId == PAT_AUTO)
            return;
    }
    if ((segIdx == _segPress) && _pressShowing)
        return;
    startPattern(segIdx, patId);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Apply a command (main task)
void PanicButtonLEDs::applyCommand(const std::vector<uint8_t>& cmd)
{
    if (_shutdown)
        return;
    auto rgbAt = [&cmd](uint32_t i) { return ((uint32_t)cmd[i] << 16) | ((uint32_t)cmd[i + 1] << 8) | cmd[i + 2]; };
    switch (cmd[0])
    {
        case CMD_BRIGHTNESS:
        {
            _brightnessPct = std::min<uint8_t>(cmd[1], 100);
            char json[40];
            snprintf(json, sizeof(json), R"({"brightness":%d})", _brightnessPct);
            _savedSettings.setJsonDoc(json);
            _showPending = true;
            break;
        }
        case CMD_OFF:
            _ringPat = _centrePat = PAT_NONE;
            for (uint32_t s = 0; s < _ledPixels.getNumSegments(); s++)
            {
                if ((int32_t)s == _segSide)
                    continue;
                if (s < _segPat.size())
                    _segPat[s] = PAT_NONE;
                _ledPixels.stopPattern(s, true);
            }
            if (_sidePat != PAT_AUTO)
            {
                _sidePat = PAT_AUTO;
                _sideStatusCode = -1;
            }
            _pressShowing = false;
            _showPending = true;
            break;
        case CMD_SET_ALL:
            _ringPat = _centrePat = PAT_NONE;
            for (uint32_t s = 0; s < _ledPixels.getNumSegments(); s++)
            {
                if ((int32_t)s == _segSide)
                    continue;
                if (s < _segPat.size())
                    _segPat[s] = PAT_NONE;
                setSegmentRGB(s, rgbAt(1));
            }
            _showPending = true;
            break;
        case CMD_SET_LED:
        {
            // LED number as on the board: 1-12 ring (LED1 at 12 o'clock), 13 centre, 14 side
            uint8_t led = cmd[1];
            uint32_t rgb = rgbAt(2);
            int32_t segIdx = -1;
            uint32_t idx = 0;
            if ((led >= 1) && (led <= 12))
            {
                segIdx = _segRing;
                idx = led - 1;
                if (_ringPat != PAT_NONE)
                {
                    _ringPat = PAT_NONE;
                    _ledPixels.stopPattern(_segRing, true);
                }
            }
            else if (led == 13)
            {
                segIdx = _segCentre;
                _centrePat = PAT_NONE;
                _ledPixels.stopPattern(_segCentre, false);
            }
            else if (led == 14)
            {
                segIdx = _segSide;
                _sidePat = PAT_NONE;
                _ledPixels.stopPattern(_segSide, false);
            }
            if (segIdx < 0)
                break;
            _ledPixels.setRGB(segIdx, idx, (rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff, true);
            _showPending = true;
            break;
        }
        case CMD_RING:
            if (cmd[1] < PAT_COUNT)
                setSegPat(_segRing, cmd[1]);
            break;
        case CMD_CENTRE:
            if (cmd[1] < PAT_COUNT)
                setSegPat(_segCentre, cmd[1]);
            break;
        case CMD_SIDE:
            if ((cmd[1] < PAT_COUNT) || (cmd[1] == PAT_AUTO))
                setSegPat(_segSide, cmd[1]);
            break;
        case CMD_COLOUR:
            _patColour = rgbAt(1);
            // Restart the running patterns with it
            for (uint32_t s = 0; s < _segPat.size(); s++)
            {
                if ((_segPat[s] == PAT_NONE) || ((int32_t)s == _segSide) || (((int32_t)s == _segPress) && _pressShowing))
                    continue;
                startPattern(s, _segPat[s]);
            }
            break;
        case CMD_SEG_PATTERN:
            if ((cmd[1] < _ledPixels.getNumSegments()) && ((cmd[2] < PAT_COUNT) || ((cmd[2] == PAT_AUTO) && (cmd[1] == _segSide))))
                setSegPat(cmd[1], cmd[2]);
            break;
        case CMD_SEG_COLOUR:
            if (cmd[1] < _ledPixels.getNumSegments())
            {
                if (cmd[1] < _segPat.size())
                    _segPat[cmd[1]] = PAT_NONE;
                if (cmd[1] == _segRing) _ringPat = PAT_NONE;
                if (cmd[1] == _segCentre) _centrePat = PAT_NONE;
                setSegmentRGB(cmd[1], rgbAt(2));
                _showPending = true;
            }
            break;
    }
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Start a pattern on a segment (PAT_NONE: stop it and clear the segment)
void PanicButtonLEDs::startPattern(int32_t segIdx, uint8_t patId)
{
    if (segIdx < 0)
        return;
    char params[160];
    char colour[8];
    snprintf(colour, sizeof(colour), "%06x", (unsigned)(_patColour & 0xffffff));
    const char* pName = nullptr;
    switch (patId)
    {
        case PAT_RAINBOW: pName = "Rainbow"; snprintf(params, sizeof(params), "{}"); break;
        case PAT_SPIN: pName = "Spin"; snprintf(params, sizeof(params), R"({"c":"%s"})", colour); break;
        case PAT_BREATHE: pName = "Breathe"; snprintf(params, sizeof(params), R"({"rgb":"#%s","rateMs":3000})", colour); break;
        case PAT_FLASH: pName = "Flash"; snprintf(params, sizeof(params), R"({"c":"%s"})", colour); break;
        case PAT_PULSE: pName = "Flash"; snprintf(params, sizeof(params), R"({"c":"%s","n":3,"onMs":150,"offMs":150})", colour); break;
        case PAT_ALTERNATE: pName = "Alternate"; snprintf(params, sizeof(params), R"({"c":"%s"})", colour); break;
        case PAT_BEAT: pName = "Beat"; snprintf(params, sizeof(params), R"({"c":"%s"})", colour); break;
        case PAT_TILT: pName = "Tilt"; snprintf(params, sizeof(params), R"({"dev":"%s","c":"%s"})", _imuDevice.c_str(), colour); break;
        case PAT_IR1:
        case PAT_IR2:
        case PAT_IR3:
            pName = "Gauge";
            snprintf(params, sizeof(params), R"({"dev":"%s","nv":"prox%d","lo":0,"hi":100})", _lightDevice.c_str(),
                        patId == PAT_IR1 ? 0 : patId == PAT_IR2 ? 1 : 2);
            break;
        case PAT_SOUND:
            pName = "Gauge";
            snprintf(params, sizeof(params), R"({"dev":"%s","nv":"level","lo":40,"hi":90})", _micDevice.c_str());
            break;
        case PAT_BATTERY:
            pName = "Gauge";
            snprintf(params, sizeof(params), R"({"dev":"%s","nv":"battPct","lo":0,"hi":100})", _powerDevice.c_str());
            break;
        default:
            break;
    }
    if (!pName)
    {
        _ledPixels.stopPattern(segIdx, true);
        _showPending = true;
        return;
    }
    _ledPixels.stopPattern(segIdx, true);
    _ledPixels.setPattern(segIdx, pName, params);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Set every pixel of a segment (stops its pattern)
void PanicButtonLEDs::setSegmentRGB(int32_t segIdx, uint32_t rgb)
{
    if (segIdx < 0)
        return;
    _ledPixels.stopPattern(segIdx, false);
    for (uint32_t i = 0; i < _ledPixels.getNumPixels(segIdx); i++)
        _ledPixels.setRGB(segIdx, i, (rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff, true);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Power indications (from the power device's named values): shutdown, long press, and the side LED
void PanicButtonLEDs::checkPower(uint32_t nowMs)
{
    if (!Raft::isTimeout(nowMs, _lastPowerCheckMs, 50))
        return;
    _lastPowerCheckMs = nowMs;
    bool valid = false;
    int state = (int)devNamedValue(_powerDevice.c_str(), "state", valid);
    if (!valid)
        return;

    // Shutting down: everything dark (if the power device latches on again, carry on)
    bool shuttingDown = (state == 3);
    if (shuttingDown != _shutdown)
    {
        _shutdown = shuttingDown;
        if (_shutdown)
        {
            _ledPixels.stopPatterns(true);
            _ledPixels.clear(true);
            _showPending = true;
            _pressShowing = false;
            _railSettling = false;
            setRail(false);
        }
        else
        {
            for (uint32_t s = 0; s < _segPat.size(); s++)
                if (((int32_t)s != _segSide) && (_segPat[s] != PAT_NONE))
                    startPattern(s, _segPat[s]);
            if (_sidePat != PAT_AUTO)
                startPattern(_segSide, _sidePat);
            _sideStatusCode = -1;
        }
    }
    if (_shutdown)
        return;

    // Standby: everything goes dark once (patterns stopped; the rail goes off once the pixels are blank). Commands
    // still apply, so the press that wakes the button lights it at once; the side LED's power state waits until awake
    bool sbValid = false;
    bool standby = (devNamedValue(_powerDevice.c_str(), "standby", sbValid) != 0) && sbValid;
    if (standby != _standby)
    {
        _standby = standby;
        if (_standby)
        {
            _ledPixels.stopPatterns(true);
            _ledPixels.clear(true);
            _showPending = true;
            _pressShowing = false;
            _railSettling = false;
        }
        _sideStatusCode = -1;
    }

    // Long press: the ring (or the words) fills red as the press goes on; afterwards the segment's pattern resumes
    double pressPct = devNamedValue(_powerDevice.c_str(), "pressPct", valid);
    if (valid && (pressPct >= 10) && (_segPress >= 0))
    {
        if (!_pressShowing)
            _ledPixels.stopPattern(_segPress, false);
        _pressShowing = true;
        uint32_t numPix = _ledPixels.getNumPixels(_segPress);
        float lit = pressPct / 100.0f * numPix;
        for (uint32_t i = 0; i < numPix; i++)
        {
            uint32_t r = lroundf(255 * std::clamp(lit - i, 0.0f, 1.0f));
            _ledPixels.setRGB(_segPress, i, r, 0, 0, true);
        }
        _showPending = true;
    }
    else if (_pressShowing)
    {
        _pressShowing = false;
        uint8_t pat = ((uint32_t)_segPress < _segPat.size()) ? _segPat[_segPress] : PAT_NONE;
        startPattern(_segPress, pat);
    }

    // Side LED: the power state (dark in standby)
    if ((_sidePat != PAT_AUTO) || _standby)
        return;
    bool usb = devNamedValue(_powerDevice.c_str(), "usb", valid) != 0;
    bool charging = devNamedValue(_powerDevice.c_str(), "charging", valid) != 0;
    bool noBatt = devNamedValue(_powerDevice.c_str(), "batt", valid) == 2;
    int code = (state == 2) ? SIDE_CRITICAL : (state == 1) ? SIDE_LOW_BATT :
                !usb ? SIDE_ON_BATTERY : noBatt ? SIDE_USB_NO_BATT : charging ? SIDE_USB_CHARGING : SIDE_USB_CHARGED;
    if (code != _sideStatusCode)
        showSideStatus(code);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Show a power state on the side LED
void PanicButtonLEDs::showSideStatus(int code)
{
    _sideStatusCode = code;
    if (_segSide < 0)
        return;
    _ledPixels.stopPattern(_segSide, true);
    switch (code)
    {
        case SIDE_CRITICAL: _ledPixels.setPattern(_segSide, "Flash", R"({"c":"ff0000","onMs":100,"offMs":900})"); break;
        case SIDE_LOW_BATT: _ledPixels.setPattern(_segSide, "Breathe", R"({"rgb":"#ff0000","rateMs":2000})"); break;
        case SIDE_USB_CHARGING: _ledPixels.setPattern(_segSide, "Breathe", R"({"rgb":"#ff8000","rateMs":3000})"); break;
        case SIDE_USB_CHARGED: setSegmentRGB(_segSide, 0x00ff00); break;
        case SIDE_USB_NO_BATT: setSegmentRGB(_segSide, 0x00c0ff); break;
        default: _ledPixels.setPattern(_segSide, "Breathe", R"({"rgb":"#00ff00","rateMs":5000})"); break;
    }
    _showPending = true;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Before a frame is sent: brightness (every pixel scaled, and put back after) and the rail. After: restore
void PanicButtonLEDs::onShow(bool postShow, std::vector<LEDPixel>& pixels)
{
    if (postShow)
    {
        if (_unscaled.size() == pixels.size())
            pixels = _unscaled;
        return;
    }
    _unscaled = pixels;
    if (_monoAny)
        for (uint32_t i = 0; (i < pixels.size()) && (i < _monoPixel.size()); i++)
            if (_monoPixel[i])
            {
                uint8_t v = std::max({pixels[i].raw[0], pixels[i].raw[1], pixels[i].raw[2]});
                pixels[i].raw[0] = pixels[i].raw[1] = pixels[i].raw[2] = v;
            }
    if (_brightnessPct < 100)
        for (auto& pix : pixels)
            for (uint32_t c = 0; c < LEDPixel::MAX_CHANNELS; c++)
                pix.raw[c] = (uint8_t)((pix.raw[c] * _brightnessPct + 50) / 100);

    // Rail: on when any of its pixels is lit (as sent, so brightness 0 counts as blank). While it settles the frame
    // goes out blank, which the driver skips as unchanged, and checkRail() sends the real one
    _railPixelsBlank = true;
    for (uint32_t i = _railFromPixel; i < pixels.size(); i++)
        for (uint32_t c = 0; c < LEDPixel::MAX_CHANNELS; c++)
            if (pixels[i].raw[c])
                _railPixelsBlank = false;
    if (_railPin < 0)
        return;
    uint32_t nowMs = millis();
    if (!_railPixelsBlank)
    {
        _railLastLitMs = nowMs;
        if (!_railOn)
        {
            setRail(true);
            _railSettling = true;
            _railOnMs = nowMs;
        }
    }
    if (_railSettling)
        for (uint32_t i = _railFromPixel; i < pixels.size(); i++)
            pixels[i].clear();
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Rail: the real frame once the LEDs have settled after power-up; off once its pixels have been blank long
///        enough (so a pattern that blanks briefly doesn't toggle it)
void PanicButtonLEDs::checkRail(uint32_t nowMs)
{
    if (_railPin < 0)
        return;
    if (_railSettling)
    {
        if (!Raft::isTimeout(nowMs, _railOnMs, _railSettleMs))
            return;
        _railSettling = false;
        _showPending = true;
    }
    if (_railOn && _railPixelsBlank && Raft::isTimeout(nowMs, _railLastLitMs, _railOffDelayMs))
        setRail(false);
}

void PanicButtonLEDs::setRail(bool on)
{
    if ((_railPin < 0) || (on == _railOn))
        return;
    _railOn = on;
    _railSwitches++;
    gpio_set_level((gpio_num_t)_railPin, (on == _railOnLvl) ? 1 : 0);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief A named value of a device (through DeviceManager: "device.param")
double PanicButtonLEDs::devNamedValue(const char* pDevice, const char* pParam, bool& isValid) const
{
    isValid = false;
    if (!_pDeviceManager || !pDevice || !pDevice[0] || !pParam)
        return 0;
    return _pDeviceManager->getNamedValue((String(pDevice) + "." + pParam).c_str(), isValid);
}

double PanicButtonLEDs::DevManNamedValues::getNamedValue(const char* pModule, const char* param, bool& isValid) const
{
    return _pOwner->devNamedValue(pModule, param, isValid);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Named values: brightness, ring, centre, side (pattern ids)
double PanicButtonLEDs::getNamedValue(const char* pParam, bool& isFresh) const
{
    isFresh = true;
    if (strcasecmp(pParam, "brightness") == 0) return _brightnessPct;
    if (strcasecmp(pParam, "ring") == 0) return _ringPat;
    if (strcasecmp(pParam, "centre") == 0) return _centrePat;
    if (strcasecmp(pParam, "side") == 0) return _sidePat;
    int32_t segIdx = _ledPixels.getSegmentIdx(pParam);
    if ((segIdx >= 0) && ((uint32_t)segIdx < _segPat.size())) return _segPat[segIdx];
    isFresh = false;
    return 0;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Form the status bytes (layout matches resp in getDeviceTypeRecord):
///        brightness, ring, centre, side (pattern ids; side 255 = power state), colour r g b
void PanicButtonLEDs::formStatus(std::vector<uint8_t>& status) const
{
    status.clear();
    status.reserve(STATUS_LEN);
    status.push_back(_brightnessPct);
    status.push_back(_ringPat);
    status.push_back(_centrePat);
    status.push_back(_sidePat);
    status.push_back((_patColour >> 16) & 0xff);
    status.push_back((_patColour >> 8) & 0xff);
    status.push_back(_patColour & 0xff);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Status JSON (as other direct-connect devices: hex of timestamp + status)
String PanicButtonLEDs::getStatusJSON() const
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
std::vector<uint8_t> PanicButtonLEDs::getStatusBinary() const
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
String PanicButtonLEDs::getDebugJSON(bool includeBraces) const
{
    char buf[260];
    snprintf(buf, sizeof(buf), R"("bright":%d,"ring":%d,"centre":%d,"side":%d,"sideStatus":%d,"press":%d,"shutdown":%d,"colour":"%06x",)"
                R"("rail":%d,"railBlank":%d,"railSw":%u,"showFails":%u)",
                _brightnessPct, _ringPat, _centrePat, _sidePat, _sideStatusCode, _pressShowing, _shutdown,
                (unsigned)(_patColour & 0xffffff), _railOn, _railPixelsBlank, (unsigned)_railSwitches, (unsigned)_showFails);
    return includeBraces ? "{" + String(buf) + "}" : String(buf);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Device info timestamp - changes when the status changes (triggers publishing)
uint32_t PanicButtonLEDs::getDeviceInfoTimestampMs(bool includeElemOnlineStatusChanges, bool includePollDataUpdates) const
{
    return _statusChangeMs;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Device type record: status attributes and actions (pattern names map to the opcode and pattern id)
bool PanicButtonLEDs::getDeviceTypeRecord(DeviceTypeRecordDynamic& devTypeRec) const
{
    // Pattern maps: {"off":"0500","rainbow":"0501",...} for the ring, centre and side
    auto patternMap = [](uint8_t opcode, bool withAuto) {
        String map = "{";
        char entry[40];
        for (uint8_t id = 0; id < PAT_COUNT; id++)
        {
            snprintf(entry, sizeof(entry), R"(%s"%s":"%02x%02x")", id ? "," : "", PATTERN_KEYS[id], opcode, id);
            map += entry;
        }
        if (withAuto)
        {
            snprintf(entry, sizeof(entry), R"(,"power":"%02xff")", opcode);
            map += entry;
        }
        return map + "}";
    };
    // Other configured segments (the Lucy board's dont, panic, words): a pattern action each, 09<seg><pattern>
    String segActions;
    for (uint32_t s = 0; s < _segNames.size(); s++)
    {
        const String& name = _segNames[s];
        if ((name.length() == 0) || ((int32_t)s == _segRing) || ((int32_t)s == _segCentre) || ((int32_t)s == _segSide))
            continue;
        segActions += R"~(,{"n":")~" + name + R"~(","map":{)~";
        char entry[40];
        for (uint8_t id = 0; id < PAT_COUNT; id++)
        {
            snprintf(entry, sizeof(entry), R"(%s"%s":"%02x%02x%02x")", id ? "," : "", PATTERN_KEYS[id], CMD_SEG_PATTERN, (unsigned)s, id);
            segActions += entry;
        }
        segActions += R"~(},"desc":"Pattern on the )~" + name + R"~( LEDs"})~";
    }
    bool wordsBoard = (_segRing < 0) && (_ledPixels.getSegmentIdx("words") >= 0);
    String json =
        String(R"~({"name":"PanicButton LEDs","desc":")~") +
        (wordsBoard ? R"~(7 LEDs: three under DON'T (dont), three under PANIC (panic), both together (words), and the hidden side LED (shows the power state))~"
                    : R"~(14 LEDs: LED1-12 a clock face (LED1 at 12 o'clock by the USB connector), LED13 the centre, LED14 the side LED (shows the power state))~") +
        R"~(","manu":"Rob Dobson","type":"PanicButtonLEDs","clas":["LED"],)~"
        R"~("resp":{"b":)~" + String(STATUS_LEN) + R"~(,"a":[)~"
            R"~({"n":"brightness","t":"B","u":"%","r":[0,100],"f":"d","o":"uint8","desc":"Brightness"},)~"
            R"~({"n":"ring","t":"B","r":[0,255],"f":"d","o":"uint8","desc":"Ring pattern (0 off or set directly, 1 rainbow, 2 spin, 3 breathe, 4 tilt, 5 ir1, 6 ir2, 7 sound, 8 battery, 9 flash, 10 ir3, 11 alternate, 12 beat, 13 pulse)"},)~"
            R"~({"n":"centre","t":"B","r":[0,255],"f":"d","o":"uint8","desc":"Centre pattern (as ring)"},)~"
            R"~({"n":"side","t":"B","r":[0,255],"f":"d","o":"uint8","vs":false,"desc":"Side LED pattern (255: the power state)"},)~"
            R"~({"n":"colour","t":"B[3]","r":[0,255],"f":"d","o":"uint8","vs":false,"desc":"Pattern colour (r, g, b)"})~"
        R"~(]},)~"
        R"~("actions":[)~"
            R"~({"n":"brightness","t":"B","w":"01","r":[0,100],"d":)~" + String(_brightnessPct) + R"~(,"desc":"Brightness (%, saved)"},)~"
            R"~({"n":"off","w":"02","desc":"Ring and centre off"},)~"
            R"~({"n":"setAll","t":"BBB","w":"03","r":[0,255],"desc":"Ring and centre to one colour (r, g, b)"},)~"
            R"~({"n":"setLed","t":"BBBB","w":"04","r":[0,255],"desc":"One LED (1-12 the clock face from 12 o'clock, 13 centre, 14 side), then r, g, b"},)~"
            R"~({"n":"ring","map":)~" + patternMap(CMD_RING, false) + R"~(,"desc":"Ring pattern"},)~"
            R"~({"n":"centre","map":)~" + patternMap(CMD_CENTRE, false) + R"~(,"desc":"Centre pattern"},)~"
            R"~({"n":"side","map":)~" + patternMap(CMD_SIDE, true) + R"~(,"desc":"Side LED pattern (power: show the power state)"},)~"
            R"~({"n":"colour","t":"BBB","w":"08","r":[0,255],"desc":"Colour for spin, breathe, flash, alternate, beat and tilt (r, g, b)"})~" +
        segActions +
        R"~(]})~";

    devTypeRec = DeviceTypeRecordDynamic(getConfiguredDeviceType().c_str(), "", "", "", "", STATUS_LEN, json.c_str(), nullptr);
    return true;
}
