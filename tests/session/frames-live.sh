#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail
umask 077
: "${JAVA_HOME:?provide the host JDK}"
src=$(cd -- "$(dirname -- "$0")" && pwd)
guest=$src/../../boot/session/android
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
mkdir -m700 "$tmp"/{run,home}
"$JAVA_HOME/bin/javac" --release 17 -Xlint:all -Werror -d "$tmp" \
    "$guest/FrameStream.java" "$guest/SessionLink.java" "$src/FramePeer.java" "$src/SessionPeer.java"
flags=(-O2 -Wall -Wextra -Werror -std=c++20 -fPIC)
jni=(-shared -I"$JAVA_HOME/include" -I"$JAVA_HOME/include/linux")
c++ "${flags[@]}" "${jni[@]}" "$guest/frame-jni.cpp" -o "$tmp/libuke_frames.so"
c++ "${flags[@]}" "${jni[@]}" "$src/poll.cpp" -o "$tmp/libuke_test_poll.so"
qt_flags=$(pkg-config --cflags --libs Qt6Gui Qt6Test)
read -ra qt <<< "$qt_flags"
c++ "${flags[@]}" "$src/frames-live.cpp" -o "$tmp/client" "${qt[@]}"
c++ "${flags[@]}" "$src/frames-native.cpp" -o "$tmp/native"
"$tmp/native"
run_session() {
env -i PATH=/usr/bin:/bin HOME="$tmp/home" XDG_RUNTIME_DIR="$tmp/run" \
    XDG_SESSION_TYPE=wayland XDG_CONFIG_HOME="$tmp/home" XDG_CACHE_HOME="$tmp/home" \
    XDG_DATA_HOME="$tmp/home" UKE_SESSION_TEST=virtual JAVA_HOME="$JAVA_HOME" "$@" \
    timeout -k 3 30 dbus-run-session -- kwin_wayland --virtual --no-lockscreen --width 960 \
    --height 600 --output-count 2 --no-kactivities --no-global-shortcuts \
    --socket uke-test --exit-with-session "$tmp/client" 2>&1 | tee "$tmp/log"
}
if [[ $# == 2 && $1 == --canvas ]]; then
    [[ -x $2 && $2 == /* ]]
    run_session "UKE_SESSION_CANVAS=$2"
    grep -qF 'PASS Android 17 task matching with simulated Shell callbacks' "$tmp/log"
    grep -qF 'PASS Android picker identity, reinstall, profile and SystemUI task checks' "$tmp/log"
    grep -qF 'PASS Android 17 window lock with simulated keyguard' "$tmp/log"
    grep -qF 'PASS Android 17 task windows' "$tmp/log"
    grep -qF 'PASS Android 17 Canvas pixel samples' "$tmp/log"
    grep -qF 'PASS Android 17 Canvas to two Wayland outputs' "$tmp/log"
    grep -qF 'PASS Android default display reassigned' "$tmp/log"
    grep -qF 'PASS Android MotionEvent' "$tmp/log"
    exit 0
fi
run_session
grep -qF 'PASS Java/JNI' "$tmp/log"
grep -qF 'PASS session supervisor' "$tmp/log"
if [[ $# == 1 || $# == 2 ]]; then
    [[ -x $1 && $1 == /* ]]
    run_session "UKE_FRAME_ARM64=$1"
    grep -qF 'PASS ARM64' "$tmp/log"
    if [[ $# == 2 ]]; then
        [[ -x $2 && $2 == /* ]]
        run_session "UKE_SESSION_ART=$2"
        grep -qE '^PASS session supervisor,.* on ART$' "$tmp/log"
    fi
else
    [[ $# == 0 ]]
fi
