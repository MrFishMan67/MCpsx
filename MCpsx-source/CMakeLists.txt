# Build (needs PSn00bSDK installed and PSN00BSDK_LIBS set to .../lib/libpsn00b):
#   cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=$PSN00BSDK_LIBS/cmake/sdk.cmake
#   cmake --build build
# Then run build/gritstone.exe (a PS1 executable) in an emulator such as DuckStation.
cmake_minimum_required(VERSION 3.21)
project(gritstone LANGUAGES C ASM)
psn00bsdk_add_executable(gritstone GPREL main.c)
psn00bsdk_add_cd_image(iso gritstone iso.xml DEPENDS gritstone)
