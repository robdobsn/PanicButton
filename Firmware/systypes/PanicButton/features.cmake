# Include common features
include("${BUILD_CONFIG_DIR}/../Common/features.cmake")

# PanicButton: the panic button (devdocs/panic-button-plan.md)
# PANICBUTTON_VOICE compiles in the one component that sends microphone audio off the device (plan 6.3)
add_compile_definitions(PANICBUTTON_VOICE)

# This build's own file system image (action sequences, flash-resident clips)
set(FS_IMAGE_PATH "../PanicButton/FSImage")

# The web UI (plan 8.1): a React + Parcel app in WebUI/, built by Raft's WebUI step inside the build container
# (npm install, npm run build, gzip) and copied over FSImage into fs.bin. Only top-level .html/.js/.css files are
# taken, so the app has no images or subfolders.
set(UI_SOURCE_PATH "../PanicButton/WebUI")

# microSD (FAT) at /sd over SPI - for the v0.1 board modified so that the socket's DAT3/CS is on GPIO1 rather than
# the PSRAM chip select (pins in SysTypes.json FileManager). Both forms are needed: RaftCore reads the environment
# variable (ESP-IDF resolves component requirements before CMake variables are visible) and RaftSysMods the variable
set(RAFT_ENABLE_SD 1)
set(ENV{RAFT_ENABLE_SD} "1")
