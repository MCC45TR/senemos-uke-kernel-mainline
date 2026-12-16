#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
mkdir -m700 "$tmp"/{run,home}
c++ -O2 -Wall -Wextra -Werror -std=c++20 -fPIC "$(dirname "$0")/wayland-live.cpp" \
    -o "$tmp/client" $(pkg-config --cflags --libs Qt6Gui Qt6Test)
# Keep the session bus, KScreen settings and Wayland socket off the user's desktop.
env -i PATH=/usr/bin:/bin HOME="$tmp/home" XDG_RUNTIME_DIR="$tmp/run" \
    XDG_SESSION_TYPE=wayland XDG_CONFIG_HOME="$tmp/home" XDG_CACHE_HOME="$tmp/home" \
    XDG_DATA_HOME="$tmp/home" UKE_SESSION_TEST=virtual \
    timeout -k 3 25 dbus-run-session -- kwin_wayland --virtual --no-lockscreen --width 960 \
    --height 600 --output-count 2 --no-kactivities --no-global-shortcuts \
    --socket uke-test --exit-with-session "$tmp/client" 2>&1 | tee "$tmp/log"
grep -qF 'PASS independent outputs' "$tmp/log"
