#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail
umask 077
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
here=$(dirname "$0")
src="$here/../../boot/session"
"$(pkg-config --variable=libexecdir Qt6Core)/moc" "$src/seat.hpp" -o "$tmp/seat.cpp"
flags=(-fPIC -Wall -Wextra -Werror -std=c++20 -O2)
c++ "${flags[@]}" -fsyntax-only "$src/frontend.cpp" $(pkg-config --cflags Qt6DBus Qt6Gui)
c++ "${flags[@]}" "$here/seat-live.cpp" "$tmp/seat.cpp" \
    -o "$tmp/client" $(pkg-config --cflags --libs Qt6DBus Qt6Gui)
timeout -k 2 25 env -i PATH=/usr/bin:/bin HOME="$tmp" XDG_RUNTIME_DIR="$tmp" \
    XDG_SESSION_TYPE=wayland UKE_SEAT_FIXTURE=private dbus-run-session -- kwin_wayland \
    --virtual --no-lockscreen --width 960 --height 600 --output-count 2 --no-kactivities \
    --no-global-shortcuts --socket uke-seat --exit-with-session "$tmp/client" 2>&1 | tee "$tmp/log"
grep -qF 'PASS login1 snapshots' "$tmp/log"
