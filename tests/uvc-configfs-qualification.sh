#!/usr/bin/bash
# SPDX-License-Identifier: MIT
set -euo pipefail
export LC_ALL=C

usage() {
    printf "Usage: %s [serve UDC VID PID pattern|/dev/videoN]\n" "$0" >&2
    exit 2
}
[[ $EUID == 0 ]] || usage
serve=false
if [[ $# != 0 ]]; then
    [[ $# == 5 && $1 == serve && $2 =~ ^[A-Za-z0-9._-]+$ &&
       $3 =~ ^0x[0-9A-Fa-f]{4}$ && $4 =~ ^0x[0-9A-Fa-f]{4}$ ]] || usage
    [[ $5 == pattern || $5 =~ ^/dev/video[0-9]+$ ]] || usage
    udc=$2
    vid=$3
    pid=$4
    camera=$5
    serve=true
    [[ -d /sys/class/udc/$udc ]] || { printf "Requested UDC is unavailable.\n" >&2; exit 3; }
    grep -Fq "[device]" /sys/class/typec/port0/data_role || {
        printf "The USB port must already be in device mode.\n" >&2; exit 3; }
fi
grep -zxq xiaomi,uke /proc/device-tree/compatible
[[ $(findmnt -n -o FSTYPE /sys/kernel/config) == configfs ]]
exec 9>/run/lock/uke-uvc-configfs.lock
flock -n 9

root=/sys/kernel/config/usb_gadget
loaded_composite=false
if [[ ! -d $root ]]; then
    modprobe libcomposite
    loaded_composite=true
fi
gadget=$root/uke_uvc_qualification
[[ ! -e $gadget ]]
mkdir "$gadget"
function=$gadget/functions/uvc.usb0
stream=$function/streaming
control=$function/control
owns_udc=false

cleanup() {
    local result=$?
    trap - EXIT
    if $owns_udc && [[ $(cat "$gadget/UDC") == "$udc" ]]; then
        printf "\n" >"$gadget/UDC" || exit 5
    fi
    if [[ -r $gadget/UDC && -n $(cat "$gadget/UDC") ]]; then
        printf 'UVC qualification acquired unexpected UDC ownership.\n' >&2
        exit 5
    fi
    for link in "$gadget/configs/c.1/uvc.usb0" "$stream/class/fs/h" "$stream/class/hs/h" \
        "$stream/class/ss/h" "$stream/header/h/yuyv" "$control/class/fs/h" "$control/class/ss/h"; do
        [[ ! -L $link ]] || unlink "$link" || result=6
    done
    for directory in "$gadget/configs/c.1" "$stream/header/h" "$stream/uncompressed/yuyv/qvga" \
        "$stream/uncompressed/yuyv" "$control/header/h" "$function" "$gadget"; do
        [[ ! -d $directory ]] || rmdir "$directory" || result=6
    done
    if $loaded_composite; then
        modprobe -r usb_f_uvc 2>/dev/null || :
        modprobe -r libcomposite 2>/dev/null || :
    fi
    exit "$result"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' HUP TERM
mkdir "$gadget/configs/c.1" "$function"
mkdir "$stream/uncompressed/yuyv"
mkdir "$stream/uncompressed/yuyv/qvga" "$stream/header/h" "$control/header/h"
frame=$stream/uncompressed/yuyv/qvga
printf '320\n' >"$frame/wWidth"
printf '240\n' >"$frame/wHeight"
printf '153600\n' >"$frame/dwMaxVideoFrameBufferSize"
printf '6144000\n' >"$frame/dwMinBitRate"
printf '6144000\n' >"$frame/dwMaxBitRate"
printf '2000000\n' >"$frame/dwDefaultFrameInterval"
printf '2000000\n' >"$frame/dwFrameInterval"
ln -s "$stream/uncompressed/yuyv" "$stream/header/h/yuyv"
for speed in fs hs ss; do ln -s "$stream/header/h" "$stream/class/$speed/h"; done
for speed in fs ss; do ln -s "$control/header/h" "$control/class/$speed/h"; done
ln -s "$function" "$gadget/configs/c.1/uvc.usb0"
[[ -z $(cat "$gadget/UDC") ]]
for file in wWidth wHeight dwMaxVideoFrameBufferSize dwFrameInterval; do
    printf '%s=%s\n' "$file" "$(cat "$frame/$file")"
done
printf 'uvc_function=configured udc=unbound\n'
if $serve; then
    shopt -s nullglob
    declare -A video_before=()
    for node in /sys/class/video4linux/video*; do video_before["$node"]=1; done
    for claim in "$root"/*/UDC; do
        [[ $(cat "$claim") != "$udc" ]] || {
            printf 'Requested controller already belongs to another gadget.\n' >&2
            exit 4
        }
    done
    printf '%s\n' "$vid" >"$gadget/idVendor"
    printf '%s\n' "$pid" >"$gadget/idProduct"
    printf '%s\n' "$udc" >"$gadget/UDC"
    owns_udc=true
    videos=()
    for ((attempt=0; attempt<20; ++attempt)); do
        videos=()
        for node in /sys/class/video4linux/video*; do
            [[ ! -v video_before["$node"] && -r $node/function_name ]] || continue
            [[ $(cat "$node/function_name") == "${function##*/}" ]] || continue
            video=/dev/${node##*/}
            if [[ -c $video ]]; then videos+=("$video"); fi
        done
        if ((${#videos[@]})); then break; fi
        sleep 0.05
    done
    [[ ${#videos[@]} == 1 ]] || {
        printf 'Could not identify the newly registered UVC output.\n' >&2
        exit 4
    }
    if [[ $camera == pattern ]]; then
        source=(videotestsrc is-live=true pattern=smpte)
    else
        [[ -c $camera && $camera != "${videos[0]}" ]] || exit 4
        source=(v4l2src "device=$camera")
    fi
    gst-launch-1.0 -q "${source[@]}" ! videoconvert ! videoscale ! videorate \
        ! 'video/x-raw,format=YUY2,width=320,height=240,framerate=5/1' \
        ! uvcsink "v4l2sink::device=${videos[0]}"
fi
