# Brutally MoHAA for Quest (standalone Android)

OpenMoHAA built for Quest 2, Pro, 3 and 3S (arm64 Android), without Gradle.
Output: `build/BrutallyMoHAA-Quest.apk`.

This is the plain build: the game runs flat, in a panel, with a Bluetooth gamepad or keyboard
and mouse. VR (OpenXR, head tracking, Touch controllers) comes in once the PCVR work lands.

## Building (Linux)

```sh
export NDK=<Android NDK r27c>
export ANDROID_HOME=<Android SDK with platforms/android-34 and build-tools/35.0.0>
export OMH_DEPS=<a folder for the sources below>
export OMH_KEYSTORE=<the app's debug keystore; made on the first build>
android/fetch_deps.sh       # SDL2 2.32.8, OpenAL Soft 1.24.3, gl4es (pinned, checksummed)
android/build_native.sh -j8
android/build_apk.sh
```

Needs CMake 3.25 or newer, Ninja, flex, bison and a JDK (17 or newer).
Keep the same keystore between builds, or the headset refuses to update the app over the old
one. It never goes in Git.

## Playing

1. Install the APK with SideQuest or Rookie.
2. Copy the `main`, `mainta` and `maintt` folders from Medal of Honor: Allied Assault
   (for example the GOG War Chest) to `/sdcard/BrutallyMoHAA` on the headset.
3. Open the app and allow "All files access" when asked, then open it again.
   Settings and saves go in `/sdcard/BrutallyMoHAA/home`.
4. The log is in `adb logcat -s BrutallyMoHAA OMOHAA SDL`.

## Where things are

| Part | From |
| --- | --- |
| Engine changes for Android (`code/`, `cmake/`) | Emile Belanger's OpenMoHAA Android port, via cricastrocoli/openmohaa (branch rp6-android), GPL-2.0; engine-level commits only |
| `android/cmake/android.cmake`, `gl4es.cmake`, `glue/android_glue.c` | adapted from cricastrocoli/openmohaa-android (GPL-2.0) |
| `glue/android_input.c`, `app/` | this port |
| SDL2, OpenAL Soft, gl4es | downloaded by `fetch_deps.sh` (zlib, LGPL-2.0, MIT) |
