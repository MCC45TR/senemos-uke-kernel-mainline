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
    "$guest/FrameStream.java" "$src/FramePeer.java"
flags=(-O2 -Wall -Wextra -Werror -std=c++20 -fPIC)
c++ "${flags[@]}" -shared -I"$JAVA_HOME/include" -I"$JAVA_HOME/include/linux" \
    "$guest/frame-jni.cpp" "$src/poll.cpp" -o "$tmp/libuke_frames.so"
c++ "${flags[@]}" "$src/frames-live.cpp" -o "$tmp/client" $(pkg-config --cflags --libs Qt6Gui)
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
run_session
grep -qF 'PASS Java/JNI' "$tmp/log"
if [[ $# == 1 ]]; then
    [[ -x $1 && $1 == /* ]]
    run_session "UKE_FRAME_ARM64=$1"
    grep -qF 'PASS ARM64' "$tmp/log"
else
    [[ $# == 0 ]]
fi
