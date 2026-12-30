idf_component_register(
    SRCS
        "PanicButtonSynth.cpp"
        "ESP32Synth.cpp"
    INCLUDE_DIRS
        "."
    REQUIRES
        RaftCore
        esp_driver_i2s
        esp_driver_gpio
        esp_timer
)

# ESP32Synth limits sized for the PanicButton (upstream defaults are 80 voices, 100 wavetables/samples and four 4 KB
# SD stream buffers - far more RAM than needed here). one stream slot for sound clips from the file system (a 4096-sample ring buffer, 8 KB, so an IMA ADPCM block of 2041 samples fits)
target_compile_definitions(${COMPONENT_LIB} PUBLIC
    MAX_VOICES=12
    MAX_WAVETABLES=16
    MAX_SAMPLES=16
    MAX_ARP_NOTES=8
    MAX_STREAMS=1
    STREAM_BUF_SAMPLES=4096
)

# Upstream ESP32Synth code uses designated initializers that leave fields zeroed (not an error)
set_source_files_properties(ESP32Synth.cpp PROPERTIES COMPILE_OPTIONS "-Wno-missing-field-initializers")
