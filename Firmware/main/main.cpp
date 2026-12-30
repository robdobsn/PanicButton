/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// Main entry point
//
/////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#include "RaftCoreApp.h"
#include "RegisterSysMods.h"
#include "RegisterWebServer.h"
#include "MainSysMod.h"
#include "RaftBusSystem.h"
#include "BusI2C.h"
#include "DeviceFactory.h"
#include "PanicButtonSynth.h"
#include "PanicButtonPower.h"
#include "PanicButtonLight.h"
#include "PanicButtonLEDs.h"
#include "PanicButtonMic.h"
#include "PanicButtonModes.h"
#include "HomeLink.h"
#ifdef PANICBUTTON_VOICE
#include "PanicButtonVoice.h"
#endif
#include "driver/gpio.h"

// PanicButton POWER_EN (U1 pin 38 = GPIO42) - keeps the 3V3 LDO enabled (on battery AND on USB)
// It is first driven high and put into pad-hold by the bootloader hook in
// bootloader_components/panicbutton_boot_hooks. While held, writes to this pin do not reach the pad - to
// power the board off: gpio_set_level(pin, 0) then gpio_hold_dis(pin)
static constexpr gpio_num_t PANICBUTTON_POWER_EN_PIN = GPIO_NUM_42;

// microSD over SPI (PanicButton board, modified 2026-11-30: the socket's DAT3/CS is cut from GPIO26 - the PSRAM chip
// select - and wired to GPIO1, test pad TP8). The board has no pull-ups on CMD (GPIO34, MOSI), DAT0 (GPIO35, MISO)
// or DAT3 (GPIO1, CS), so the chip's internal pull-ups (about 45k) are enabled here before the file system starts
// and again after it (the SPI driver reconfigures the pads). DAT3 high before the first command keeps the card in
// its SD-mode idle state until the host selects it; MISO high stops the bus reading noise with no card fitted
static constexpr gpio_num_t PANICBUTTON_SD_PULLUP_PINS[] = { GPIO_NUM_1, GPIO_NUM_34, GPIO_NUM_35 };
static void panicButtonSDPullups()
{
    for (gpio_num_t pin : PANICBUTTON_SD_PULLUP_PINS)
        gpio_pullup_en(pin);
}

// Create the app
RaftCoreApp raftCoreApp;

// Entry point
extern "C" void app_main(void)
{
    // Latch power on (already done by the bootloader hook - repeated here in case an older
    // bootloader without the hook is on the device). Pad hold keeps it high through resets.
    gpio_set_level(PANICBUTTON_POWER_EN_PIN, 1);
    gpio_set_direction(PANICBUTTON_POWER_EN_PIN, GPIO_MODE_OUTPUT);
    gpio_hold_en(PANICBUTTON_POWER_EN_PIN);

    // Pull the SD card lines up before the file system (a SysMod set up in the first loop) touches them
    panicButtonSDPullups();

    // Register SysMods from RaftSysMods library
    RegisterSysMods::registerSysMods(raftCoreApp.getSysManager());

    // Register WebServer from RaftWebServer library
    RegisterSysMods::registerWebServer(raftCoreApp.getSysManager());

    // Register BusI2C (the IMU and the fuel gauge)
    raftBusSystem.registerBus("I2C", BusI2C::createFn);

    // Register the synth device class (created from DevMan.Devices "class": "PanicButtonSynth")
    deviceFactory.registerDevice("PanicButtonSynth", PanicButtonSynth::create);

    // Register the power device class (button, USB, charging, battery, auto-off)
    deviceFactory.registerDevice("PanicButtonPower", PanicButtonPower::create);

    // Register the light device class (IR finger sensors and ambient light)
    deviceFactory.registerDevice("PanicButtonLight", PanicButtonLight::create);

    // Register the LED device class (the clock-face ring, centre and side LEDs)
    deviceFactory.registerDevice("PanicButtonLEDs", PanicButtonLEDs::create);

    // Register the microphone device class (sound level and the wake word - no audio leaves it)
    deviceFactory.registerDevice("PanicButtonMic", PanicButtonMic::create);

    // Register the mode engine (the panic button's modes and action sequences; only created if configured)
    deviceFactory.registerDevice("PanicButtonModes", PanicButtonModes::create);

#ifdef PANICBUTTON_VOICE
    // Register voice assist (PanicButton only: the one component that sends microphone audio off the device, to
    // Home Assistant's speech to text - see PanicButtonVoice.h)
    deviceFactory.registerDevice("PanicButtonVoice", PanicButtonVoice::create);
#endif

    // Register the Home Assistant link SysMod (created only when the SysType's config has HomeLink.enable)
    raftCoreApp.registerSysMod("HomeLink", HomeLink::create, false);

    // Register sysmod
    raftCoreApp.registerSysMod("MainSysMod", MainSysMod::create, true);

    // Loop forever
    bool firstLoopDone = false;
    while (1)
    {
        // Loop the app
        raftCoreApp.loop();

        // Raft's loop never sleeps, keeping this core flat out; in standby (only the button and the power state to
        // watch) it rests between passes so the core idles
        if (PanicButtonPower::inStandby())
            vTaskDelay(pdMS_TO_TICKS(PanicButtonPower::STANDBY_LOOP_SLEEP_MS));

        // The SysMods (FileManager included, so the SD card is mounted or not by now) are set up in the first
        // loop; put the SD pull-ups back in case the SPI driver cleared them
        if (!firstLoopDone)
        {
            firstLoopDone = true;
            panicButtonSDPullups();
        }
    }
}
