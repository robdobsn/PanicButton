////////////////////////////////////////////////////////////////////////////////
//
// PanicButtonLEDs.h
//
// The PanicButton's 14 addressable LEDs as a Raft device (static, created from
// DevMan.Devices with "class": "PanicButtonLEDs"). The chain on GPIO14 is LED14 (the
// side LED, always powered) then LED1-13 on a rail switched by GPIO41. Seen from
// the top with the USB connector at 12 o'clock, LED1-12 are a clock face (LED1
// at 12 o'clock, clockwise) and LED13 is the centre. Segments (SysTypes):
// "side" (chain 0), "ring" (chain 1-12), "centre" (chain 13).
//
// It wraps RaftCore's LEDPixels (strips, segments, patterns, RMT driver) and
// adds what LEDPixelsDevice lacks: a type record with actions and status, so
// the dashboard, Scratch and scripts can use the LEDs; a brightness setting;
// PanicButton patterns (PanicButtonLEDPatterns.h); the power indications: the side LED
// shows the power state, the ring fills during a long press, and everything
// goes dark at shutdown; and the LED rail switch (GPIO41, LED1-13). The rail
// is switched here rather than by LEDPixels' pwrPin so that the LEDs get a
// settle time after power-up before their first frame (a frame sent as the rail
// comes on is lost), the rail isn't toggled by patterns that blank briefly, and
// it goes off at once at shutdown.
//
// Actions can arrive from any task (scripts call the API from their own task),
// so they're queued and applied in loop(): patterns run on the main task.
//
// Other boards (the Lucy Panic Button: 7 LEDs, three under each of the words
// DON'T and PANIC) configure their own segments. Every configured segment gets
// an action of its name (a pattern by name), and a JSON command
// ({"seg":"words","pattern":"Alternate","params":{...}}, {"seg":"dont","rgb":"ff0000"},
// {"seg":"words","off":1}) carries pattern parameters that the binary actions
// cannot (devman/cmdjson, and the C++ API used by the mode engine). The long
// press shows on the ring if there is one, else on a segment called "words".
//
////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <vector>
#include <mutex>
#include "RaftDevice.h"
#include "RaftJsonNVS.h"
#include "LEDPixels.h"
#include "NamedValueProvider.h"

class PanicButtonLEDs : public RaftDevice
{
public:
    PanicButtonLEDs(const char* pDeviceClassName, const char* pConfigStr);
    virtual ~PanicButtonLEDs();

    // Create function (for the device factory)
    static RaftDevice* create(const char* pClassName, const char* pDevConfigJson)
    {
        return new PanicButtonLEDs(pClassName, pDevConfigJson);
    }

    // RaftDevice overrides
    virtual void setup() override;
    virtual void loop() override;
    virtual String getStatusJSON() const override;
    virtual std::vector<uint8_t> getStatusBinary() const override;
    virtual String getDebugJSON(bool includeBraces) const override;
    virtual uint32_t getDeviceInfoTimestampMs(bool includeElemOnlineStatusChanges, bool includePollDataUpdates) const override;
    virtual bool getDeviceTypeRecord(DeviceTypeRecordDynamic& devTypeRec) const override;
    virtual String getConfiguredDeviceType() const override { return "PanicButtonLEDs"; }
    virtual RaftRetCode sendCmdBinary(uint32_t formatCode, const uint8_t* pData, uint32_t dataLen) override;
    virtual RaftRetCode sendCmdJSON(const char* jsonCmd) override;
    virtual double getNamedValue(const char* pParam, bool& isFresh) const override;

    // C++ API (any task; applied in loop()): a pattern with parameters on a named segment, a colour, or off
    bool segPattern(const char* pSegName, const char* pPatternName, const char* pParamsJson);
    bool segColour(const char* pSegName, uint32_t rgb);
    bool segOff(const char* pSegName);
    bool hasSegment(const char* pSegName) const { return _ledPixels.getSegmentIdx(pSegName) >= 0; }

    // Command opcodes (first byte of a binary command = an action's "w")
    static constexpr uint8_t CMD_BRIGHTNESS = 0x01;     // % (0-100)
    static constexpr uint8_t CMD_OFF = 0x02;            // ring and centre off (the side LED goes back to the power state)
    static constexpr uint8_t CMD_SET_ALL = 0x03;        // r g b: ring and centre
    static constexpr uint8_t CMD_SET_LED = 0x04;        // led (1-14, as on the board) r g b
    static constexpr uint8_t CMD_RING = 0x05;           // pattern id
    static constexpr uint8_t CMD_CENTRE = 0x06;         // pattern id
    static constexpr uint8_t CMD_SIDE = 0x07;           // pattern id, or PAT_AUTO (the power state)
    static constexpr uint8_t CMD_COLOUR = 0x08;         // r g b: colour for the patterns that take one
    static constexpr uint8_t CMD_SEG_PATTERN = 0x09;    // segment index, pattern id (any configured segment)
    static constexpr uint8_t CMD_SEG_COLOUR = 0x0a;     // segment index, r g b

    // Pattern ids (the status reports them; the ring/centre/side actions map names to them)
    enum PatternId : uint8_t
    {
        PAT_NONE = 0,       // off, or set directly (setAll / setLed)
        PAT_RAINBOW = 1,
        PAT_SPIN = 2,
        PAT_BREATHE = 3,
        PAT_TILT = 4,
        PAT_IR1 = 5,        // gauge: IR1 proximity
        PAT_IR2 = 6,        // gauge: IR2 proximity
        PAT_SOUND = 7,      // gauge: sound level
        PAT_BATTERY = 8,    // gauge: battery %
        PAT_FLASH = 9,
        PAT_IR3 = 10,       // gauge: IR3 proximity
        PAT_ALTERNATE = 11, // first half of the segment, then the second (the two words)
        PAT_BEAT = 12,      // a flash per beat, colours cycling
        PAT_PULSE = 13,     // three flashes then off
        PAT_COUNT,
        PAT_AUTO = 0xff     // side LED: the power state
    };

private:
    // LEDs (RaftCore)
    LEDPixels _ledPixels;
    int32_t _segRing = -1;
    int32_t _segCentre = -1;
    int32_t _segSide = -1;
    int32_t _segPress = -1;             // where a long press shows (the ring, else "words")
    std::vector<String> _segNames;      // configured segment names, by index
    // Pixels shown in white only (segments configured with "mono": 1): under a printed message only brightness
    // comes through, so a colour is sent as white at the brightness of its strongest channel
    std::vector<bool> _monoPixel;
    bool _monoAny = false;
    std::vector<uint8_t> _segPat;       // pattern id running on each segment (PAT_NONE: off or set directly)
    void setSegPat(int32_t segIdx, uint8_t patId);
    static int patternIdFromName(const String& name);

    // Named values for the patterns (through DeviceManager: "device.param")
    class DevManNamedValues : public NamedValueProvider
    {
    public:
        PanicButtonLEDs* _pOwner = nullptr;
        virtual double getNamedValue(const char* pModule, const char* param, bool& isValid) const override;
    };
    DevManNamedValues _namedValues;
    double devNamedValue(const char* pDevice, const char* pParam, bool& isValid) const;

    // Config
    String _powerDevice = "power";
    String _lightDevice = "light";
    String _micDevice = "mic";
    String _imuDevice = "1_6a";
    uint32_t _pubMs = 200;

    // Settings (actions; brightness saved in NVS)
    uint8_t _brightnessPct = 30;
    uint32_t _patColour = 0x0080ff;
    uint8_t _ringPat = PAT_NONE;
    uint8_t _centrePat = PAT_NONE;
    uint8_t _sidePat = PAT_AUTO;
    RaftJsonNVS _savedSettings{"panicleds"};

    // Commands queued for loop()
    std::mutex _cmdMutex;
    std::vector<std::vector<uint8_t>> _cmdQueue;
    std::vector<String> _jsonQueue;
    static constexpr uint32_t CMD_QUEUE_MAX = 32;
    void applyCommand(const std::vector<uint8_t>& cmd);
    void applyJsonCommand(const String& cmd);

    // Power indications
    uint32_t _lastPowerCheckMs = 0;
    int _sideStatusCode = -1;           // power state shown on the side LED (when PAT_AUTO)
    bool _pressShowing = false;         // the ring is showing a long press
    bool _shutdown = false;             // dark until the board goes off (or the power device latches on again)
    bool _standby = false;              // the power device's standby: dark once, commands still apply
    void checkPower(uint32_t nowMs);
    void showSideStatus(int code);

    // Patterns
    void startPattern(int32_t segIdx, uint8_t patId);
    void setSegmentRGB(int32_t segIdx, uint32_t rgb);

    // Frames: commands and the rail request a show, loop() sends one frame per pass and keeps it pending if the
    // driver dropped it (busy with the previous frame)
    bool _showPending = false;
    uint32_t _showFails = 0;

    // Brightness: applied to every pixel as it's sent (scaled before, restored after)
    std::vector<LEDPixel> _unscaled;
    void onShow(bool postShow, std::vector<LEDPixel>& pixels);

    // LED rail (config railPin etc.): on when any pixel from railFromPixel on is lit, off after they've all been
    // blank for railOffDelayMs. The frame that switches the rail on is sent blank (the LEDs are still powering up)
    // and the real one follows after railSettleMs
    int _railPin = -1;
    bool _railOnLvl = true;
    uint32_t _railSettleMs = 5;
    uint32_t _railOffDelayMs = 1000;
    uint32_t _railFromPixel = 1;
    bool _railOn = false;
    bool _railSettling = false;
    uint32_t _railOnMs = 0;
    bool _railPixelsBlank = true;       // the last frame's rail pixels (as wanted, before any blanking)
    uint32_t _railLastLitMs = 0;
    uint32_t _railSwitches = 0;
    void setRail(bool on);
    void checkRail(uint32_t nowMs);

    // Published status
    std::vector<uint8_t> _status;
    uint32_t _statusChangeMs = 0;
    uint32_t _lastStatusCheckMs = 0;
    void formStatus(std::vector<uint8_t>& status) const;
    static constexpr uint32_t STATUS_LEN = 7;

    static constexpr const char* MODULE_PREFIX = "PanicButtonLEDs";
};
