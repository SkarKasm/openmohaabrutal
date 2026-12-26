#!/bin/bash
# Packs the Quest APK from the CMake build's apk-libs without Gradle (no Gradle or plugin
# downloads), as the Brutally MoHAA app: its own package id and signing key, so it installs
# beside an official OpenMoHAA VR release instead of over it.
#   ANDROID_HOME=<SDK: platforms/android-34, build-tools/35.0.0> ANDROID_NDK_HOME=<NDK> \
#   OMH_KEYSTORE=<keystore, made on the first build> \
#   misc/android/pack_apk_nogradle.sh <build dir, e.g. build-gl1> [output.apk]
# Keep the same keystore between builds, or the headset refuses to update the app. Never in Git.
set -e
cd "$(dirname "$0")/../.."
ROOT=$PWD
: "${ANDROID_HOME:?}" "${ANDROID_NDK_HOME:?}" "${OMH_KEYSTORE:?}"
B=$(cd "${1:?build dir}" && pwd)
APK=${2:-$B/BrutallyMoHAA-VR-Quest.apk}
PKG=${OMH_PACKAGE:-com.brutallymohaa.vr}
VCODE=${OMH_VERSION_CODE:-25}
VNAME=${OMH_VERSION_NAME:-0.83.0-vr0.2.0-bm16}
LABEL=${OMH_LABEL:-MoH Brutal Assault}
BT=$ANDROID_HOME/build-tools/35.0.0
JAR=$ANDROID_HOME/platforms/android-34/android.jar
TC=$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64
LIBS=$B/apk-libs/arm64-v8a
PROPS=$B/apk-libs/../android-build.properties
SDLJAVA=$(sed -n "s/^sdlJavaDir=//p" "$PROPS")
OUT=$B/apk-nogradle
rm -rf "$OUT"; mkdir -p "$OUT"/{classes,lib/arm64-v8a,res/values,assets/main}

# Java: SDL's activity classes (from the SDL the engine was linked with) and ours
javac --release 8 -nowarn -encoding UTF-8 -classpath "$JAR" -d "$OUT/classes" \
	$(find "$SDLJAVA" misc/android/app/src/main/java -name '*.java') 2>&1 | grep -v "^warning\|^Note" || true
( cd "$OUT/classes" && jar cf ../classes.jar . )
"$BT/d8" --release --min-api 29 --lib "$JAR" --output "$OUT" "$OUT/classes.jar"

cp "$LIBS"/*.so "$OUT/lib/arm64-v8a/"
"$TC/bin/llvm-strip" --strip-unneeded "$OUT/lib/arm64-v8a"/*.so

# files the launcher copies into the game's main folder: the VR settings (the log is kept in
# main/qconsole.log, for reading over adb) and the gore's shaders and texture
{ cat misc/android/autoexec.cfg; printf '\n// MoH Brutal Assault: keep the console log in main/qconsole.log\nseta logfile 1\n'; } \
	> "$OUT/assets/main/autoexec.cfg"
python3 misc/brutalgore/make_brutalgore_pk3.py "$OUT/assets/main" >/dev/null

# resources: the app's icon, our label
cp -r misc/android/app/src/main/res/mipmap "$OUT/res/"
cat > "$OUT/res/values/strings.xml" <<XML
<?xml version="1.0" encoding="utf-8"?>
<resources><string name="app_name">$LABEL</string></resources>
XML
# The manifest has no package (Gradle's namespace adds it): org.openmoh.openmohaa is where the
# activity class lives; --rename-manifest-package then gives the app its own id.
sed 's|<manifest xmlns:android="http://schemas.android.com/apk/res/android"|& package="org.openmoh.openmohaa"|' \
	misc/android/app/src/main/AndroidManifest.xml > "$OUT/AndroidManifest.xml"
"$BT/aapt2" compile --dir "$OUT/res" -o "$OUT/res.zip"
"$BT/aapt2" link -I "$JAR" --manifest "$OUT/AndroidManifest.xml" -o "$OUT/base.apk" "$OUT/res.zip" -A "$OUT/assets" \
	--min-sdk-version 29 --target-sdk-version 32 --version-code "$VCODE" --version-name "$VNAME" \
	--rename-manifest-package "$PKG"
( cd "$OUT" && zip -q -r base.apk classes.dex && zip -q -0 -r base.apk lib )
"$BT/zipalign" -f -p 4 "$OUT/base.apk" "$OUT/aligned.apk"

[ -f "$OMH_KEYSTORE" ] || keytool -genkeypair -keystore "$OMH_KEYSTORE" -storepass android -keypass android \
	-alias debug -dname "CN=Brutally MoHAA Quest debug" -keyalg RSA -keysize 2048 -validity 10000 >/dev/null 2>&1
"$BT/apksigner" sign --ks "$OMH_KEYSTORE" --ks-pass pass:android --key-pass pass:android --out "$APK" "$OUT/aligned.apk"
"$BT/apksigner" verify "$APK"
ls -la "$APK"
