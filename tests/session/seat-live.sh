#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail
umask 077
[[ $# == 0 || ( $# == 2 && $1 == --canvas ) ]] || {
    echo "Usage: $0 [--canvas CANVAS_ROOT]" >&2
    exit 2
}
canvas=
if [[ $# == 2 ]]; then
    canvas=$(realpath -e "$2")
    [[ -x $canvas/frames-canvas.sh && -x $canvas/qemu-aarch64-static ]]
fi
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
here=$(dirname "$0")
src="$here/../../boot/session"
"$(pkg-config --variable=libexecdir Qt6Core)/moc" "$src/seat.hpp" -o "$tmp/seat.cpp"
flags=(-fPIC -Wall -Wextra -Werror -std=c++20 -O2)
qt_flags=$(pkg-config --cflags --libs Qt6DBus Qt6Widgets)
read -ra qt <<<"$qt_flags"
c++ "${flags[@]}" "$src/frontend.cpp" "$tmp/seat.cpp" \
    -o "$tmp/frontend" "${qt[@]}"
c++ "${flags[@]}" "$here/seat-live.cpp" "$tmp/seat.cpp" \
    -o "$tmp/client" "${qt[@]}"
if [[ ${UKE_TEST_SUBIDS:-0} == 1 ]]; then
    # Determine the expected mapping independently of the three workers.
    mapfile -t ids < <(unshare --map-root-user --map-auto -- \
        awk '$1 == 1 && $3 > 1000 {print $2 + 999}' /proc/self/{uid,gid}_map)
    [[ ${#ids[@]} == 2 ]]
    XDG_RUNTIME_DIR="$tmp" timeout -k 2 25 "$tmp/client" --mapped "${ids[@]}"
fi
timeout -k 2 25 env -i PATH=/usr/bin:/bin HOME="$tmp" XDG_RUNTIME_DIR="$tmp" \
    XDG_SESSION_TYPE=wayland UKE_SEAT_FIXTURE=private dbus-run-session -- kwin_wayland \
    --virtual --no-lockscreen --width 960 --height 600 --output-count 2 --no-kactivities \
    --no-global-shortcuts --socket uke-seat --exit-with-session "$tmp/client" 2>&1 | tee "$tmp/log"
grep -qF 'PASS login1 snapshots' "$tmp/log"
# Exercise the actual fixed executable and bus paths inside an isolated
# mount namespace. Never register a fixture on the machine's system bus.
tmp=$(realpath -e "$tmp")
cat >"$tmp/launch" <<'EOF'
#!/usr/bin/env bash
set -Eeuo pipefail
work=$XDG_RUNTIME_DIR
bindings=()
if [[ -n $UKE_GUEST_ROOT ]]; then
    for item in frames-canvas.sh app abi system apex generated qemu-aarch64-static; do
        bindings+=(--ro-bind "$(realpath -e "$UKE_GUEST_ROOT/$item")" "/canvas/$item")
    done
fi
exec bwrap --die-with-parent --unshare-user --unshare-ipc --unshare-net \
    --ro-bind /usr /usr --ro-bind /etc /etc --symlink usr/lib64 /lib64 --symlink usr/bin /bin \
    --proc /proc --dev /dev --tmpfs /run --dir /run/dbus \
    --tmpfs /usr/libexec --ro-bind "$work/frontend" /usr/libexec/uke-android-session \
    "${bindings[@]}" --bind "$work" "$work" --chdir "$work" -- "$work/client" --launch
EOF
chmod 700 "$tmp/launch"
timeout -k 2 85 env -i PATH=/usr/bin:/bin HOME="$tmp" XDG_RUNTIME_DIR="$tmp" UKE_GUEST_ROOT="$canvas" \
    XDG_SESSION_TYPE=wayland UKE_SEAT_FIXTURE=private dbus-run-session -- kwin_wayland \
    --virtual --no-lockscreen --width 960 --height 600 --output-count 2 --no-kactivities \
    --no-global-shortcuts --socket uke-seat --exit-with-session "$tmp/launch" 2>&1 | tee "$tmp/launch.log"
grep -qF 'PASS launched Wayland frontend' "$tmp/launch.log"
grep -qF 'PASS local consent before guest signal, revocation and fresh seat check' "$tmp/launch.log"
grep -qF 'PASS immutable ROM and server pin, exclusive launch and clean retry' "$tmp/launch.log"
grep -qF 'PASS server exit revoked live windows despite retained channels' "$tmp/launch.log"
grep -qF 'PASS lock between authenticated connection and ticket echo' "$tmp/launch.log"
grep -qF 'PASS stale, malformed and descriptor-bearing window requests rejected' "$tmp/launch.log"
grep -qF 'PASS Qt window close, safe default, cancellation, withdrawal and logout' "$tmp/launch.log"
if [[ -n $canvas ]]; then
    grep -qF 'PASS standalone frontend and ARM64 Canvas on both outputs' "$tmp/launch.log"
    [[ $(grep -cF 'Task channel HUP and EOF' "$tmp/launch.log") == 4 ]]
    grep -qF 'PASS host endpoint received by Android manager across namespaces' "$tmp/launch.log"
    grep -qF 'PASS Android rejected nine transfers including wrong user and serial' "$tmp/launch.log"
    grep -qF 'PASS return to original profile and lock reject stale window grants' "$tmp/launch.log"
    grep -qF 'PASS absent Android worker timed out and released the socket' "$tmp/launch.log"
    grep -qF 'PASS private mount and pinned Android process' "$tmp/launch.log"
    grep -qF 'PASS standalone frontend and ARM64 task pair locked together' "$tmp/launch.log"
else
    grep -qF 'PASS unanswered Qt close prompt kept the Android window' "$tmp/launch.log"
    grep -qF 'PASS unanswered launch prompt left the guest idle' "$tmp/launch.log"
fi
