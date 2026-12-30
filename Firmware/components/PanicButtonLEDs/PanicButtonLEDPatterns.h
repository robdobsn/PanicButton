////////////////////////////////////////////////////////////////////////////////
//
// PanicButtonLEDPatterns.h
//
// LED patterns for the PanicButton (registered with LEDPixels by PanicButtonLEDs). Each runs
// on one segment (ring, centre or side) through LEDPixelIF; pixel 0 of the ring is
// LED1 at 12 o'clock and the ring runs clockwise. Colours are full scale: the
// device's brightness is applied when the pixels are sent.
//
// Params (JSON, all optional):
//   Rainbow  rateMs
//   Spin     c (#RRGGBB), rateMs, tail (pixels), dir (1 clockwise, -1 anticlockwise)
//   Flash    c, onMs, offMs, n (flashes, 0 = forever; the pattern stops after n)
//   Gauge    dev, nv (named value: dev.nv through DeviceManager), lo, hi, c (none = green to red)
//            fills clockwise from 12 o'clock, the last LED partly lit
//   Tilt     dev (the IMU), c, deadDeg: lights the ring towards the low side, brighter with more tilt
//   Alternate c, c2 (second half's colour, default c), onMs, split (pixels in the first half, default half):
//            the first part of the segment then the second, in turn (DON'T then PANIC)
//   Beat     rateMs (beat period), onMs (lit time per beat), c (none = colours cycling), n (beats, 0 forever)
//   (Breathe is RaftCore's Status pattern: rgb, rateMs)
//
////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <math.h>
#include <algorithm>
#include "RaftCore.h"
#include "LEDPatternBase.h"
#include "LEDPixelIF.h"
#include "LEDPixHSV.h"

namespace PanicButtonLEDPatterns
{

// Colour param (#RRGGBB or RRGGBB) to 0xRRGGBB
static inline uint32_t colourParam(const RaftJson& params, const char* pName, uint32_t defaultRGB)
{
    String str = params.getString(pName, "");
    if (str.length() == 0)
        return defaultRGB;
    return Raft::getRGBFromHex(str).toUint();
}

// Scale 0xRRGGBB by a factor 0..1
static inline uint32_t scaleRGB(uint32_t rgb, float factor)
{
    factor = std::clamp(factor, 0.0f, 1.0f);
    uint32_t r = lroundf(((rgb >> 16) & 0xff) * factor);
    uint32_t g = lroundf(((rgb >> 8) & 0xff) * factor);
    uint32_t b = lroundf((rgb & 0xff) * factor);
    return (r << 16) | (g << 8) | b;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Rainbow: hues round the segment, rotating
class Rainbow : public LEDPatternBase
{
public:
    Rainbow(NamedValueProvider* pNVP, LEDPixelIF& pixels) : LEDPatternBase(pNVP, pixels) {}
    static LEDPatternBase* create(NamedValueProvider* pNVP, LEDPixelIF& pixels) { return new Rainbow(pNVP, pixels); }
    void setup(const char* pParamsJson) override
    {
        RaftJson params(pParamsJson ? pParamsJson : "{}", false);
        _refreshRateMs = std::max<uint32_t>(10, params.getLong("rateMs", 40));
    }
    void loop() override
    {
        if (!Raft::isTimeout(millis(), _lastMs, _refreshRateMs))
            return;
        _lastMs = millis();
        uint32_t numPix = _pixels.getNumPixels();
        for (uint32_t i = 0; i < numPix; i++)
            _pixels.setHSV(i, (_hue + i * 360 / std::max<uint32_t>(1, numPix)) % 360, 100, 100);
        _pixels.show();
        _hue = (_hue + 6) % 360;
    }
private:
    uint32_t _lastMs = 0;
    uint32_t _hue = 0;
};

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Spin: a comet with a fading tail going round
class Spin : public LEDPatternBase
{
public:
    Spin(NamedValueProvider* pNVP, LEDPixelIF& pixels) : LEDPatternBase(pNVP, pixels) {}
    static LEDPatternBase* create(NamedValueProvider* pNVP, LEDPixelIF& pixels) { return new Spin(pNVP, pixels); }
    void setup(const char* pParamsJson) override
    {
        RaftJson params(pParamsJson ? pParamsJson : "{}", false);
        _refreshRateMs = std::max<uint32_t>(10, params.getLong("rateMs", 80));
        _rgb = colourParam(params, "c", 0x0080ff);
        _tail = std::max<int>(1, params.getLong("tail", 4));
        _dir = params.getLong("dir", 1) < 0 ? -1 : 1;
    }
    void loop() override
    {
        if (!Raft::isTimeout(millis(), _lastMs, _refreshRateMs))
            return;
        _lastMs = millis();
        int numPix = _pixels.getNumPixels();
        if (numPix <= 0)
            return;
        for (int i = 0; i < numPix; i++)
        {
            // Distance behind the head, in the direction of travel
            int dist = ((_head - i) * _dir % numPix + numPix) % numPix;
            float factor = (dist < _tail) ? (1.0f - (float)dist / _tail) : 0;
            _pixels.setRGB(i, scaleRGB(_rgb, factor * factor));
        }
        _pixels.show();
        _head = ((_head + _dir) % numPix + numPix) % numPix;
    }
private:
    uint32_t _lastMs = 0;
    uint32_t _rgb = 0;
    int _tail = 4;
    int _dir = 1;
    int _head = 0;
};

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Flash: on and off, n times (then stops) or forever
class Flash : public LEDPatternBase
{
public:
    Flash(NamedValueProvider* pNVP, LEDPixelIF& pixels) : LEDPatternBase(pNVP, pixels) {}
    static LEDPatternBase* create(NamedValueProvider* pNVP, LEDPixelIF& pixels) { return new Flash(pNVP, pixels); }
    void setup(const char* pParamsJson) override
    {
        RaftJson params(pParamsJson ? pParamsJson : "{}", false);
        _rgb = colourParam(params, "c", 0xffffff);
        _onMs = std::max<uint32_t>(10, params.getLong("onMs", 200));
        _offMs = std::max<uint32_t>(10, params.getLong("offMs", 300));
        _remaining = params.getLong("n", 0);
        _forever = (_remaining == 0);
        _isOn = false;
        _lastMs = millis() - _offMs;
    }
    void loop() override
    {
        if (!Raft::isTimeout(millis(), _lastMs, _isOn ? _onMs : _offMs))
            return;
        _lastMs = millis();
        if (!_isOn && !_forever && (_remaining == 0))
        {
            _pixels.stop();
            return;
        }
        _isOn = !_isOn;
        if (_isOn && !_forever)
            _remaining--;
        for (uint32_t i = 0; i < _pixels.getNumPixels(); i++)
            _pixels.setRGB(i, _isOn ? _rgb : 0);
        _pixels.show();
    }
private:
    uint32_t _lastMs = 0;
    uint32_t _rgb = 0;
    uint32_t _onMs = 200;
    uint32_t _offMs = 300;
    uint32_t _remaining = 0;
    bool _forever = true;
    bool _isOn = false;
};

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Gauge: a named value as a level, filling clockwise from 12 o'clock (on one LED: its brightness)
class Gauge : public LEDPatternBase
{
public:
    Gauge(NamedValueProvider* pNVP, LEDPixelIF& pixels) : LEDPatternBase(pNVP, pixels) {}
    static LEDPatternBase* create(NamedValueProvider* pNVP, LEDPixelIF& pixels) { return new Gauge(pNVP, pixels); }
    void setup(const char* pParamsJson) override
    {
        RaftJson params(pParamsJson ? pParamsJson : "{}", false);
        _refreshRateMs = std::max<uint32_t>(10, params.getLong("rateMs", 40));
        _dev = params.getString("dev", "light");
        _nv = params.getString("nv", "prox0");
        _lo = params.getDouble("lo", 0);
        _hi = params.getDouble("hi", 100);
        _hasColour = params.getString("c", "").length() > 0;
        _rgb = colourParam(params, "c", 0);
    }
    void loop() override
    {
        if (!Raft::isTimeout(millis(), _lastMs, _refreshRateMs))
            return;
        _lastMs = millis();
        bool isValid = false;
        double value = _pNamedValueProvider->getNamedValue(_dev.c_str(), _nv.c_str(), isValid);
        float level = 0;
        if (isValid && (_hi != _lo))
            level = std::clamp((float)((value - _lo) / (_hi - _lo)), 0.0f, 1.0f);
        uint32_t numPix = _pixels.getNumPixels();
        float lit = level * numPix;
        for (uint32_t i = 0; i < numPix; i++)
        {
            float factor = std::clamp(lit - i, 0.0f, 1.0f);
            uint32_t rgb = _hasColour ? _rgb : gradient(numPix > 1 ? (float)i / (numPix - 1) : level);
            _pixels.setRGB(i, scaleRGB(rgb, factor));
        }
        _pixels.show();
    }
private:
    // Green (low) through yellow to red (high)
    static uint32_t gradient(float pos)
    {
        uint32_t r = lroundf(255 * std::min(1.0f, pos * 2));
        uint32_t g = lroundf(255 * std::min(1.0f, (1 - pos) * 2));
        return (r << 16) | (g << 8);
    }
    uint32_t _lastMs = 0;
    String _dev, _nv;
    double _lo = 0, _hi = 100;
    bool _hasColour = false;
    uint32_t _rgb = 0;
};

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Tilt: the ring lights towards the low side, like a ball rolling, brighter as the tilt grows
// IMU board frame (PanicButtonIMU record): x to 3 o'clock, y to 12 o'clock, z out of the top; at rest the accelerometer
// reads +1 g along the axis pointing up, so the low side is towards (-ax, -ay)
class Tilt : public LEDPatternBase
{
public:
    Tilt(NamedValueProvider* pNVP, LEDPixelIF& pixels) : LEDPatternBase(pNVP, pixels) {}
    static LEDPatternBase* create(NamedValueProvider* pNVP, LEDPixelIF& pixels) { return new Tilt(pNVP, pixels); }
    void setup(const char* pParamsJson) override
    {
        RaftJson params(pParamsJson ? pParamsJson : "{}", false);
        _refreshRateMs = std::max<uint32_t>(10, params.getLong("rateMs", 40));
        _dev = params.getString("dev", "1_6a");
        _rgb = colourParam(params, "c", 0x00ff40);
        _deadDeg = params.getDouble("deadDeg", 3);
    }
    void loop() override
    {
        if (!Raft::isTimeout(millis(), _lastMs, _refreshRateMs))
            return;
        _lastMs = millis();
        bool xValid = false, yValid = false, zValid = false;
        double ax = _pNamedValueProvider->getNamedValue(_dev.c_str(), "ax", xValid);
        double ay = _pNamedValueProvider->getNamedValue(_dev.c_str(), "ay", yValid);
        double az = _pNamedValueProvider->getNamedValue(_dev.c_str(), "az", zValid);
        uint32_t numPix = _pixels.getNumPixels();
        if (!xValid || !yValid || !zValid || (numPix == 0))
            return;

        // Tilt from flat, and the direction of the low side (clockwise from 12 o'clock)
        double horiz = sqrt(ax * ax + ay * ay);
        double tiltDeg = atan2(horiz, fabs(az)) * 180.0 / M_PI;
        double dirDeg = atan2(-ax, -ay) * 180.0 / M_PI;
        if (dirDeg < 0)
            dirDeg += 360;
        float pos = dirDeg / 360.0 * numPix;
        float strength = std::clamp((float)((tiltDeg - _deadDeg) / 30.0), 0.0f, 1.0f);
        for (uint32_t i = 0; i < numPix; i++)
        {
            // Distance round the ring from the low point (pixels)
            float dist = fabsf(i - pos);
            dist = std::min(dist, numPix - dist);
            float factor = std::max(0.0f, 1.0f - dist / 1.5f) * strength;
            _pixels.setRGB(i, scaleRGB(_rgb, std::max(factor, 0.0f)));
        }
        _pixels.show();
    }
private:
    uint32_t _lastMs = 0;
    String _dev;
    uint32_t _rgb = 0;
    double _deadDeg = 3;
};

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Alternate: the first part of the segment, then the second, in turn (the two words of the panic button)
class Alternate : public LEDPatternBase
{
public:
    Alternate(NamedValueProvider* pNVP, LEDPixelIF& pixels) : LEDPatternBase(pNVP, pixels) {}
    static LEDPatternBase* create(NamedValueProvider* pNVP, LEDPixelIF& pixels) { return new Alternate(pNVP, pixels); }
    void setup(const char* pParamsJson) override
    {
        RaftJson params(pParamsJson ? pParamsJson : "{}", false);
        _rgb = colourParam(params, "c", 0xff0000);
        _rgb2 = colourParam(params, "c2", _rgb);
        _onMs = std::max<uint32_t>(20, params.getLong("onMs", 250));
        _split = params.getLong("split", 0);
        _first = true;
        _lastMs = millis() - _onMs;
    }
    void loop() override
    {
        if (!Raft::isTimeout(millis(), _lastMs, _onMs))
            return;
        _lastMs = millis();
        uint32_t numPix = _pixels.getNumPixels();
        uint32_t split = (_split > 0) ? std::min<uint32_t>(_split, numPix) : (numPix + 1) / 2;
        for (uint32_t i = 0; i < numPix; i++)
        {
            bool inFirst = i < split;
            bool lit = (inFirst == _first);
            _pixels.setRGB(i, lit ? (inFirst ? _rgb : _rgb2) : 0);
        }
        _pixels.show();
        _first = !_first;
    }
private:
    uint32_t _lastMs = 0;
    uint32_t _rgb = 0;
    uint32_t _rgb2 = 0;
    uint32_t _onMs = 250;
    uint32_t _split = 0;
    bool _first = true;
};

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Beat: a flash on every beat, the colour stepping round the hue circle (or fixed with c); n beats then stops
class Beat : public LEDPatternBase
{
public:
    Beat(NamedValueProvider* pNVP, LEDPixelIF& pixels) : LEDPatternBase(pNVP, pixels) {}
    static LEDPatternBase* create(NamedValueProvider* pNVP, LEDPixelIF& pixels) { return new Beat(pNVP, pixels); }
    void setup(const char* pParamsJson) override
    {
        RaftJson params(pParamsJson ? pParamsJson : "{}", false);
        _rateMs = std::max<uint32_t>(50, params.getLong("rateMs", 500));
        _onMs = std::clamp<uint32_t>(params.getLong("onMs", _rateMs / 3), 10, _rateMs);
        _hasColour = params.contains("c");
        _rgb = colourParam(params, "c", 0xffffff);
        _remaining = params.getLong("n", 0);
        _forever = (_remaining == 0);
        _hue = 0;
        _isOn = false;
        _lastMs = millis() - _rateMs;
    }
    void loop() override
    {
        uint32_t nowMs = millis();
        if (_isOn)
        {
            if (!Raft::isTimeout(nowMs, _lastMs, _onMs))
                return;
            _isOn = false;
            for (uint32_t i = 0; i < _pixels.getNumPixels(); i++)
                _pixels.setRGB(i, 0);
            _pixels.show();
            return;
        }
        if (!Raft::isTimeout(nowMs, _lastMs, _rateMs))
            return;
        if (!_forever && (_remaining == 0))
        {
            _pixels.stop();
            return;
        }
        _lastMs = nowMs;
        _isOn = true;
        if (!_forever)
            _remaining--;
        for (uint32_t i = 0; i < _pixels.getNumPixels(); i++)
        {
            if (_hasColour)
                _pixels.setRGB(i, _rgb);
            else
                _pixels.setHSV(i, (_hue + i * 20) % 360, 100, 100);
        }
        _pixels.show();
        _hue = (_hue + 47) % 360;
    }
private:
    uint32_t _lastMs = 0;
    uint32_t _rateMs = 500;
    uint32_t _onMs = 150;
    bool _hasColour = false;
    uint32_t _rgb = 0;
    uint32_t _remaining = 0;
    bool _forever = true;
    uint32_t _hue = 0;
    bool _isOn = false;
};

} // namespace PanicButtonLEDPatterns
