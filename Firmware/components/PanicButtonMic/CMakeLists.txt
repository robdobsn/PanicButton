idf_component_register(
    SRCS
        "PanicButtonMic.cpp"
        "LevelMeter.cpp"
        "WakeWord.cpp"
    INCLUDE_DIRS
        "."
    REQUIRES
        RaftCore
        esp_driver_i2s
        esp_driver_gpio
        esp_timer
)

# The wake word detector's arithmetic is the hot path (a million multiply-adds every 128 ms): speed over size
set_source_files_properties(WakeWord.cpp PROPERTIES COMPILE_OPTIONS "-O2")
