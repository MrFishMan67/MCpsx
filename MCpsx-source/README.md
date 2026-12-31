# Gritstone

An original voxel dig-and-build game for the PlayStation, written with PSn00bSDK 0.24.

## Build
Set `PSN00BSDK_LIBS` to `<sdk>/lib/libpsn00b`, put the `mipsel-none-elf` toolchain on `PATH`, then:

    cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=$PSN00BSDK_LIBS/cmake/sdk.cmake
    cmake --build build

Output: `build/gritstone.exe` (run directly in an emulator) and `build/gritstone.cue` (disc image).

## Controls
D-pad walk/turn, L1/R1 strafe, L2/R2 tilt, Cross jump, Square dig, Circle place, Select change block, Start reset.

## Known limits
No textures, sound or saving. Faces very close to the camera can vanish (no polygon clipping).
The disc image has no license data and has not been booted successfully in testing.
