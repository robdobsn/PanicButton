////////////////////////////////////////////////////////////////////////////////
//
// MainSysMod.h
//
// PanicButton board-level SysMod. The board's devices are Raft devices (the touch
// strip, IMU and gauge are RaftI2C device types; the synth and power are static
// devices), so this SysMod holds only board-level things:
// - the analog front end (PanicButtonAnalog), started from MainSysMod.analog, with
//   its watchdog in loop();
// - an optional log of the touch strip's decoded values (MainSysMod.touchLog).
//
////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <atomic>
#include "RaftArduino.h"
#include "RaftSysMod.h"

class MainSysMod : public RaftSysMod
{
public:
    MainSysMod(const char *pModuleName, RaftJsonIF& sysConfig);
    virtual ~MainSysMod();

    // Create function (for use by SysManager factory)
    static RaftSysMod* create(const char* pModuleName, RaftJsonIF& sysConfig)
    {
        return new MainSysMod(pModuleName, sysConfig);
    }

protected:

    // Setup (runs on the main task)
    virtual void setup() override final;

    // Loop (called frequently on the main task)
    virtual void loop() override final;

private:
    // Debug
    static constexpr const char *MODULE_PREFIX = "MainSysMod";

    // Touch strip log (MainSysMod.touchLog): the strip's decoded values, logged when they change. Also a check that
    // the strip's data reaches a firmware subscriber while others (dashboard, device scripts) share it
    bool _touchLogEn = false;
    String _touchLogDevice;
    uint32_t _touchLogCheckMs = 100;
    uint32_t _lastTouchLogCheckMs = 0;
    uint32_t _lastTouchLogWarnMs = 0;
    int _lastLoggedLoc = -1;
    int _lastLoggedButtons = -1;
    std::atomic<uint32_t> _touchSamples{0};
    void logTouchOnChange();
    static String maskToStr(uint16_t mask);
};
