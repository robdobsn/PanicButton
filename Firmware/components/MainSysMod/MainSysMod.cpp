////////////////////////////////////////////////////////////////////////////////
//
// MainSysMod.cpp
//
// PanicButton board-level SysMod - see MainSysMod.h
//
////////////////////////////////////////////////////////////////////////////////

#include "MainSysMod.h"
#include "RaftUtils.h"
#include "SysManagerIF.h"
#include "DeviceManager.h"
#include "PanicButtonAnalog.h"
#include "RaftJsonPrefixed.h"

MainSysMod::MainSysMod(const char *pModuleName, RaftJsonIF& sysConfig)
    : RaftSysMod(pModuleName, sysConfig)
{
}

MainSysMod::~MainSysMod()
{
    DeviceManager* pDevMan = getSysManager() ? getSysManager()->getDeviceManager() : nullptr;
    if (_touchLogEn && pDevMan)
        pDevMan->registerForDeviceData(_touchLogDevice.c_str(), nullptr, 0, this, true);
}

void MainSysMod::setup()
{
    // Analog front end (multiplexer, ADC, IR emitters): scanned on its own task, read by PanicButtonPower and PanicButtonLight
    RaftJsonPrefixed analogConfig(config, "analog");
    PanicButtonAnalog::instance().begin(analogConfig);

    // Touch strip log: touchLog.enable, touchLog.device (ID or name of the strip), touchLog.checkMs
    _touchLogEn = config.getBool("touchLog/enable", false);
    _touchLogDevice = config.getString("touchLog/device", "1_37");
    _touchLogCheckMs = config.getLong("touchLog/checkMs", 100);
    if (!_touchLogEn)
        return;

    // Subscribe through DeviceManager (it shares the device's data with every subscriber); only counted here - the
    // logged values are the device's decoded named values
    DeviceManager* pDevMan = getSysManager() ? getSysManager()->getDeviceManager() : nullptr;
    if (!pDevMan)
    {
        LOG_W(MODULE_PREFIX, "setup touchLog: no DeviceManager");
        _touchLogEn = false;
        return;
    }
    pDevMan->registerForDeviceData(_touchLogDevice.c_str(),
            [this](uint32_t, std::vector<uint8_t>, const void*) { _touchSamples++; },
            0, this);
    LOG_I(MODULE_PREFIX, "setup touchLog device %s", _touchLogDevice.c_str());
}

void MainSysMod::loop()
{
    // Watchdog: the IR emitters are forced off if the scan task stops
    PanicButtonAnalog::instance().loop();

    if (_touchLogEn)
        logTouchOnChange();
}

void MainSysMod::logTouchOnChange()
{
    if (!Raft::isTimeout(millis(), _lastTouchLogCheckMs, _touchLogCheckMs))
        return;
    _lastTouchLogCheckMs = millis();
    SysManagerIF* pSysMan = getSysManager();
    if (!pSysMan)
        return;
    String prefix = _touchLogDevice + ".";
    bool locOk = false, sizeOk = false, btnOk = false;
    int loc = (int)pSysMan->getNamedValue("DevMan", (prefix + "loc").c_str(), locOk);
    int size = (int)pSysMan->getNamedValue("DevMan", (prefix + "size").c_str(), sizeOk);
    int buttons = (int)pSysMan->getNamedValue("DevMan", (prefix + "buttons").c_str(), btnOk);
    if (!(locOk && sizeOk && btnOk))
    {
        if (Raft::isTimeout(millis(), _lastTouchLogWarnMs, 10000))
        {
            _lastTouchLogWarnMs = millis();
            LOG_W(MODULE_PREFIX, "touchLog %s values not available (is the strip online?)", _touchLogDevice.c_str());
        }
        return;
    }
    if ((loc == _lastLoggedLoc) && (buttons == _lastLoggedButtons))
        return;
    _lastLoggedLoc = loc;
    _lastLoggedButtons = buttons;
    LOG_I(MODULE_PREFIX, "touch loc %5d size %4d buttons %s (0x%04x) samples %u", loc, size,
                maskToStr((uint16_t)buttons).c_str(), buttons, (unsigned)_touchSamples.load());
}

String MainSysMod::maskToStr(uint16_t mask)
{
    char buf[17];
    for (int i = 0; i < 16; i++)
        buf[i] = (mask & (1 << i)) ? '0' + (i % 10) : '.';
    buf[16] = 0;
    return String(buf);
}
