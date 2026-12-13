#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Read-only. Run as the Plasma user with external DP connected and the same output setup.
set -euo pipefail
export LC_ALL=C
ulimit -c 0
case ${1-} in
    desktop|scanout) expected=$1 ;;
    *) echo "Usage: $0 desktop|scanout" >&2; exit 2 ;;
esac
role() {
    local state
    state=$(timeout 5s ukectl display keyboard-panel status --json)
    jq -e --arg role "$expected" '
        .kernel_role == $role and ($role != "scanout" or .policy == "auto")
    ' <<<"$state" >/dev/null || {
        printf 'Expected %s, received %s\n' "$expected" "$state" >&2
        exit 1
    }
}
role
outputs=$(timeout 6s kscreen-doctor -j)
globals=$(timeout 6s wayland-info)
grep -Fq "interface: 'wp_drm_lease_device_v1'" <<<"$globals"
has_output() {
    awk -v name="$1" '/^interface:/ { active = ($2 == "\047wl_output\047,") }
        active && $1 == "name:" && $2 == name { found = 1 }
        END { exit !found }' <<<"$globals"
}
has_output DP-1
if [[ $expected == desktop ]]; then
    has_output DSI-1
elif has_output DSI-1; then
    echo 'DSI is still a desktop output' >&2
    exit 1
fi
# Limit the report to geometry and mode identifiers. Do not log EDIDs.
layout=$(jq -ceS --arg role "$expected" '
    [.outputs[] | select(.enabled and .connected)
     | {name,priority,pos,scale,rotation,currentModeId}] | sort_by(.name)
    | select(map(.name) == (if $role == "desktop" then ["DP-1","DSI-1"] else ["DP-1"] end))
' <<<"$outputs")
role
printf '%s\n' "$layout"
