idf_component_register(
    SRCS
        "PanicButtonVoice.cpp"
    INCLUDE_DIRS
        "."
    REQUIRES
        RaftCore
        PanicButtonMic
        PanicButtonSynth
        HomeLink
        esp_driver_i2s
        esp_driver_gpio
        esp_timer
)

# This component sends microphone audio off the device (to Home Assistant's speech to text) and is only built
# into the PanicButton SysType: main.cpp registers it under PANICBUTTON_VOICE (systypes/PanicButton/features.cmake)
