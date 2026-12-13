#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Verify Iris resolution changes with the V4L2 OUTPUT queue active.
set -euo pipefail

codec=${1:-}
case $codec in
    h264|hevc|vp9) ;;
    *)
        printf 'Usage: %s {h264|hevc|vp9} fixture ssh [options] user@uke\n' "$0" >&2
        printf 'Fixture: one stream with 24 frames each at 1280x720, 1920x1080, 1280x720. Use Annex B for H.264/HEVC or IVF for VP9.\n' >&2
        exit 2
        ;;
esac
if (( $# < 3 )) || [[ ! -f $2 || ! -r $2 ]]; then
    printf 'A readable fixture and an SSH command are required.\n' >&2
    exit 2
fi
sample=$2
shift 2
size=$(stat -Lc %s -- "$sample")
if (( size == 0 || size > 2 * 1024 * 1024 )); then
    printf 'The fixture must be between 1 byte and 2 MiB.\n' >&2
    exit 2
fi
read -r digest _ < <(sha256sum < "$sample")

remote=$(cat <<'REMOTE'
set -euo pipefail
export LC_ALL=C GST_DEBUG_NO_COLOR=1
umask 077
ulimit -f 4096

tr '\0' '\n' </proc/device-tree/compatible | grep -Fx xiaomi,uke >/dev/null
device_info=$(v4l2-ctl -D -d /dev/video0)
grep -E 'Bus info[[:space:]]*: platform:aa00000\.video-codec:de$' <<< "$device_info"
printf '# Linux %s\n' "$(uname -r)"
gst-launch-1.0 --version

scratch=$(mktemp -d /dev/shm/uke-iris-drc.XXXXXX)
cleanup() {
    rm -f -- "$scratch/stream" "$scratch/frames.log" "$scratch/gstreamer.log" "$scratch"/ioctl.log.*
    rmdir -- "$scratch"
}
trap cleanup EXIT
trap 'exit 143' HUP TERM
head -c 2097153 > "$scratch/stream"
[[ $(stat -c %s "$scratch/stream") -le 2097152 ]]
printf '%s  %s\n' "$2" "$scratch/stream" | sha256sum -c

case $1 in
    h264) chain=(h264parse '!' video/x-h264,stream-format=byte-stream,alignment=au '!' v4l2h264dec) ;;
    hevc) chain=(h265parse '!' video/x-h265,stream-format=byte-stream,alignment=au '!' v4l2h265dec) ;;
    vp9) chain=(ivfparse '!' vp9parse '!' v4l2vp9dec) ;;
esac

code=0
GST_DEBUG=v4l2videodec:5,v4l2bufferpool:4 GST_DEBUG_FILE="$scratch/gstreamer.log" timeout --kill-after=3 16 \
    strace -ff -ttt -y -qq -P /dev/video0 -e trace=ioctl -o "$scratch/ioctl.log" \
    gst-launch-1.0 -v filesrc "location=$scratch/stream" '!' "${chain[@]}" \
    name=iris output-io-mode=mmap capture-io-mode=mmap '!' \
    identity name=frames silent=false '!' fakesink sync=false > "$scratch/frames.log" 2>&1 || code=$?

frames_ok=0
awk '
    /GstIdentity:frames.GstPad:sink: caps =/ {
        group++
        print
        width = group == 2 ? 1920 : 1280
        height = group == 2 ? 1080 : 720
        if (!index($0, "width=(int)" width ", height=(int)" height)) bad = 1
    }
    /GstIdentity:frames: last-message = chain/ { count[group]++ }
    /Got EOS from element/ { eos++; print }
    /ERROR|WARNING/ { print }
    END {
        for (i = 1; i <= group; i++) printf "Segment %d: %d frames\n", i, count[i]
        exit (bad || eos != 1 || group != 3 || count[0] || count[1] != 24 || count[2] != 24 || count[3] != 24)
    }
' "$scratch/frames.log" || frames_ok=$?
events_ok=0
awk '/<iris> Received resolution change/ { events++; print } END { exit (events != 2) }' \
    "$scratch/gstreamer.log" || events_ok=$?

printf '\nV4L2 transitions\n'
trace_ok=0
# One trace file per thread keeps blocking ioctls from splitting across lines.
sort -s -k1,1n "$scratch"/ioctl.log.* | awk '
    /VIDIOC_SUBSCRIBE_EVENT.*V4L2_EVENT_SOURCE_CHANGE.* = 0/ { subscribed++; print }
    /VIDIOC_DQEVENT.* = 0/ && !drain { events++; print }
    /VIDIOC_STREAMON.*VIDEO_OUTPUT_MPLANE.* = 0/ { output_on++; print }
    /VIDIOC_STREAMOFF.*VIDEO_OUTPUT_MPLANE.* = 0/ {
        output_off++
        if (!drain || capture_on != 3) premature = 1
        print
    }
    /VIDIOC_REQBUFS.*VIDEO_CAPTURE_MPLANE/ && /count=[1-9]/ && / = 0$/ { pools++; print }
    /VIDIOC_STREAMON.*VIDEO_CAPTURE_MPLANE.* = 0/ {
        capture_on++
        if (events != capture_on || pools != capture_on || output_on != 1 || output_off) premature = 1
        print
    }
    /VIDIOC_STREAMOFF.*VIDEO_CAPTURE_MPLANE.* = 0/ && !drain { capture_restarts++; print }
    /VIDIOC_DECODER_CMD.* = 0/ && capture_on == 3 { drain++; print }
    /VIDIOC_DQBUF.*V4L2_BUF_FLAG_(ERROR|LAST)/ { print }
    END {
        exit (premature || !subscribed || events != 3 || output_on != 1 || output_off != 1 ||
              capture_on != 3 || capture_restarts != 2 || !drain)
    }
' || trace_ok=$?

if (( code || frames_ok || events_ok || trace_ok )); then
    printf 'Iris dynamic resolution failed (pipeline=%d frames=%d events=%d ioctls=%d).\n' \
        "$code" "$frames_ok" "$events_ok" "$trace_ok" >&2
    exit 1
fi
printf '%s: two resolution changes, 72 frames, one coded OUTPUT stream.\n' "$1"
REMOTE
)
printf -v quoted '%q' "$remote"
"$@" "bash -c $quoted bash $codec $digest" < "$sample"
