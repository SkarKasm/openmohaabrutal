#!/bin/bash
# Packs the Quest APK from android/build_native.sh's output, without Gradle.
#   ANDROID_HOME=<SDK with platforms/android-34 and build-tools/35.0.0> NDK=... OMH_DEPS=... \
#   [OMH_KEYSTORE=<keystore>] android/build_apk.sh [output.apk]
# The keystore is made on the first build if it isn't there. Keep the same one between builds,
# or the headset refuses to update the app over the old one. Never put it in Git.
set -e
cd "$(dirname "$0")/.."
ROOT=$PWD
: "${ANDROID_HOME:?}" "${NDK:?}" "${OMH_DEPS:?}"
B=${OMH_BUILD:-$ROOT/build/android-arm64}
KS=${OMH_KEYSTORE:-$ROOT/android/debug.keystore}
APK=${1:-$ROOT/build/BrutallyMoHAA-Quest.apk}
BT=$ANDROID_HOME/build-tools/35.0.0
JAR=$ANDROID_HOME/platforms/android-34/android.jar
TC=$NDK/toolchains/llvm/prebuilt/linux-x86_64
OUT=$B/apk
rm -rf "$OUT"; mkdir -p "$OUT"/{java,classes,lib/arm64-v8a}

# Java: SDL2's activity classes and ours
cp -r "$OMH_DEPS/SDL2-2.32.8/android-project/app/src/main/java/org" "$OUT/java/"
cp -r android/app/java/com "$OUT/java/"
javac --release 8 -nowarn -encoding UTF-8 -classpath "$JAR" -d "$OUT/classes" \
	$(find "$OUT/java" -name '*.java') 2>&1 | grep -v "^warning\|^Note" || true
( cd "$OUT/classes" && jar cf ../classes.jar . )
"$BT/d8" --release --min-api 29 --lib "$JAR" --output "$OUT" "$OUT/classes.jar"

# native libraries (Android only loads code from the APK's lib folder)
L=$OUT/lib/arm64-v8a
cp "$B/Release/libmain.so" "$B/Release/libmohaa_cgame_dev.so" "$B/Release/libmohaa_game_dev.so" "$L/"
cp "$B/libGL4ES.so" "$B/sdl2/libSDL2.so" "$B/openal/libopenal.so" "$L/"
cp "$TC/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so" "$L/"
"$TC/bin/llvm-strip" --strip-unneeded "$L"/*.so

# resources, manifest, then the package
"$BT/aapt2" compile --dir android/app/res -o "$OUT/res.zip"
"$BT/aapt2" link -I "$JAR" --manifest android/app/AndroidManifest.xml -o "$OUT/base.apk" \
	"$OUT/res.zip" --min-sdk-version 29 --target-sdk-version 32
( cd "$OUT" && zip -q -r base.apk classes.dex lib )
"$BT/zipalign" -f -p 4 "$OUT/base.apk" "$OUT/aligned.apk"

[ -f "$KS" ] || keytool -genkeypair -keystore "$KS" -storepass android -keypass android -alias debug \
	-dname "CN=Brutally MoHAA Quest debug" -keyalg RSA -keysize 2048 -validity 10000 >/dev/null 2>&1
"$BT/apksigner" sign --ks "$KS" --ks-pass pass:android --key-pass pass:android --out "$APK" "$OUT/aligned.apk"
"$BT/apksigner" verify "$APK"
ls -la "$APK"
