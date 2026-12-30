////////////////////////////////////////////////////////////////////////////////
//
// PanicButton bootloader hooks
//
// The PanicButton 3V3 LDO (U7) is only enabled while the power button is held
// unless POWER_EN (U1 pin 38 = GPIO42) is driven high. R29 (100k) pulls
// POWER_EN low and R28 (2.2M) pulls LDO_EN low - so this is true on USB power
// too. Driving POWER_EN here (a few ms after power-on) means the button only
// needs a short press, rather than being held until app_main() runs.
//
// The pad is also put into "hold" so that it stays high through software,
// watchdog and USB (esptool) resets - the hold is in the RTC domain and is only
// cleared by a power-on reset or gpio_hold_dis().
//
////////////////////////////////////////////////////////////////////////////////

#include "esp_rom_gpio.h"
#include "hal/gpio_ll.h"
#include "soc/gpio_struct.h"

#define PANICBUTTON_POWER_EN_GPIO 42

// Tells the linker to include this file (the hooks are weak symbols)
void bootloader_hooks_include(void)
{
}

// Called before bootloader initialisation - BSS, flash etc are not set up so
// only direct register access is used here
void bootloader_before_init(void)
{
    // Set output level before enabling the output so there is no low glitch
    gpio_ll_set_level(&GPIO, PANICBUTTON_POWER_EN_GPIO, 1);
    esp_rom_gpio_pad_select_gpio(PANICBUTTON_POWER_EN_GPIO);
    gpio_ll_output_enable(&GPIO, PANICBUTTON_POWER_EN_GPIO);
    gpio_ll_hold_en(&GPIO, PANICBUTTON_POWER_EN_GPIO);
}
