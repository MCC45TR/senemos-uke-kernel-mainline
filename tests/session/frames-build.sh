#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Offline only. Build private Android artifacts for the isolated PC checks.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 4 ]] || {
    echo "Usage: $0 ANDROID_ARM64_CXX ANDROID_JAR D8_JAR NEW_DIRECTORY" >&2
    exit 2
}
: "${JAVA_HOME:?provide the host JDK}"
src=$(cd -- "$(dirname -- "$0")" && pwd)
guest=$src/../../boot/session/android
cxx=$(realpath -s -- "$1")
sdk=$(realpath -e -- "$2")
d8=$(realpath -e -- "$3")
out=$(realpath -sm -- "$4")
[[ -x $cxx && -f $sdk && -f $d8 && ! -e $out && ! -L $out ]]
work=$(mktemp -d -- "$(dirname -- "$out")/.frames.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
mkdir "$work/result"
"$JAVA_HOME/bin/javac" --release 17 -Xlint:all -Werror -cp "$sdk" -d "$work/classes" \
    "$guest/FrameStream.java" "$guest/HostedDisplay.java" "$guest/ContactRoute.java" \
    "$guest/SessionLink.java" "$guest/HostedSession.java" "$guest/HostedOutputs.java"
"$JAVA_HOME/bin/java" -cp "$d8" com.android.tools.r8.D8 --min-api 35 --map-diagnostics warning error \
    --lib "$sdk" --output "$work/result" "$work"/classes/org/senemos/session/*.class
flags=(-O2 -Wall -Wextra -Werror -std=c++20 -fno-exceptions -fno-rtti -nostdlib++
       -fvisibility=hidden -mbranch-protection=standard -fstack-protector-strong
       -Wl,-z,relro,-z,now,-z,defs,-z,max-page-size=16384)
"$cxx" "${flags[@]}" -fPIC -shared -Wl,-soname,libuke_frames.so \
    "$guest/frame-jni.cpp" -o "$work/result/libuke_frames.so"
"$cxx" "${flags[@]}" -fPIE -pie -Wl,--no-as-needed -L"$work/result" \
    "$src/frames-native.cpp" -luke_frames -o "$work/result/probe"
(
    cd "$work/result"
    [[ -s classes.dex ]]
    for f in libuke_frames.so probe; do
        readelf -h "$f" | grep -E 'Machine:[[:space:]]+AArch64$' >/dev/null
    done
    readelf -d probe | grep -F 'Shared library: [libuke_frames.so]' >/dev/null
    readelf -W --dyn-syms libuke_frames.so > "$work/symbols"
    for method in readPacket write; do
        grep -Eq "GLOBAL +DEFAULT +[0-9]+ +Java_org_senemos_session_FrameStream_${method}$" "$work/symbols"
    done
    for method in send recv discard; do
        grep -Eq "GLOBAL +DEFAULT +[0-9]+ +Java_org_senemos_session_SessionLink_${method}$" "$work/symbols"
    done
    sha256sum classes.dex libuke_frames.so probe > SHA256SUMS
)
mv -nT -- "$work/result" "$out"
[[ ! -e $work/result ]]
echo 'Built Android display classes, JNI library and isolated native probe. No application installed.'
