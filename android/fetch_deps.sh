#!/bin/sh
# Downloads the third-party sources the Android build adds into $OMH_DEPS (kept out of Git):
# SDL2 2.32.8, OpenAL Soft 1.24.3, gl4es (emileb's android_new branch, which has
# initialize_gl4es, as the engine's Android changes expect).
set -eu
: "${OMH_DEPS:?set OMH_DEPS to a folder for the sources}"
mkdir -p "$OMH_DEPS"; cd "$OMH_DEPS"
get() {  # url file sha256 dir-in-archive name
	if [ -d "$5" ]; then echo "$5: already there"; return; fi
	curl -fsSL -o "$2" "$1"
	echo "$3  $2" | sha256sum -c -
	tar xzf "$2"; rm "$2"
	[ "$4" = "$5" ] || mv "$4" "$5"
}
get https://github.com/libsdl-org/SDL/releases/download/release-2.32.8/SDL2-2.32.8.tar.gz SDL2.tgz \
	0ca83e9c9b31e18288c7ec811108e58bac1f1bb5ec6577ad386830eac51c787e SDL2-2.32.8 SDL2-2.32.8
get https://codeload.github.com/kcat/openal-soft/tar.gz/refs/tags/1.24.3 openal.tgz \
	7e1fecdeb45e7f78722b776c5cf30bd33934b961d7fd2a11e0494e064cc631ce openal-soft-1.24.3 openal-soft-1.24.3
get https://codeload.github.com/emileb/gl4es/tar.gz/fb286f8e97c8873a71d0ad4bc010fde1aca36442 gl4es.tgz \
	41d2087dd3a8f50cad3db1d98da49dc660f415aea813056c54b9dce6247ade67 gl4es-fb286f8e97c8873a71d0ad4bc010fde1aca36442 gl4es
echo "Sources ready in $OMH_DEPS"
