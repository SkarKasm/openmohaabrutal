#!/bin/bash
# Builds OpenMoHAA for Quest (arm64-v8a Android): libmain.so (client with the GL1 renderer),
# the game modules, SDL2, OpenAL Soft and gl4es.
#   NDK=<Android NDK r27> OMH_DEPS=<android/fetch_deps.sh folder> android/build_native.sh
set -e
cd "$(dirname "$0")/.."
: "${NDK:?set NDK to the Android NDK folder}" "${OMH_DEPS:?set OMH_DEPS}"
B=${OMH_BUILD:-$PWD/build/android-arm64}
cmake -S . -B "$B" -G Ninja \
	-DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
	-DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 -DANDROID_STL=c++_shared \
	-DCMAKE_BUILD_TYPE=Release -DOMH_DEPS="$OMH_DEPS" \
	-DCMAKE_PROJECT_openmohaa_INCLUDE="$PWD/android/cmake/android.cmake"
cmake --build "$B" "$@"
cmake --build "$B" --target OpenAL GL4ES "$@"
