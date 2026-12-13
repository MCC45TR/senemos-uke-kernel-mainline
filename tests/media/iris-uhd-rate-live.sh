#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
umask 077

[[ $(uname -r) == "${1:?Expected the running kernel release}" ]]
tr '\0' '\n' </proc/device-tree/compatible | grep -Fxq xiaomi,uke
[[ $(</sys/class/video4linux/video1/name) == qcom-iris-encoder ]]
[[ -r /dev/video1 && -w /dev/video1 ]]
work=$(mktemp -d "/run/user/$(id -u)/uke-iris-prepared-rate.XXXXXXXX")
sample_pid=
cleanup() {
    if [[ -n $sample_pid ]]; then
        kill "$sample_pid" 2>/dev/null || true
        wait "$sample_pid" 2>/dev/null || true
    fi
    rm -rf -- "$work"
}
trap cleanup EXIT

sample_resources() {
    local sample start highest zone name temp status power label=$1
    local battery=/sys/class/power_supply/qcom-battmgr-bat
    start=$(date +%s)
    for ((sample=0; sample<40; sample++)); do
        highest=0
        for zone in /sys/class/thermal/thermal_zone*; do
            [[ -r $zone/type && -r $zone/temp ]] || continue
            name=$(<"$zone/type")
            [[ $name == cpu* || $name == gpu* ]] || continue
            temp=$(<"$zone/temp")
            if [[ $temp =~ ^[0-9]+$ ]] && (( temp>highest )); then
                highest=$temp
            fi
        done
        status=$(<"$battery/status")
        power=$(<"$battery/power_now")
        printf '%s\t%s\t%d\t%s\t%s\n' "$label" "$(( $(date +%s)-start ))" "$highest" "$status" "$power"
        sleep 1
    done
}
[[ $(df -Pk "$work" | awk 'NR==2 {print $4}') -ge 262144 ]]

frames=1920
frames_in_loop=12
gst-launch-1.0 -q videotestsrc pattern=ball num-buffers="$frames_in_loop" motion=sweep \
    ! 'video/x-raw,format=NV12,width=3840,height=2160,framerate=60/1' \
    ! multifilesink location="$work/input-%02d.nv12"
for file in "$work"/input-*.nv12; do
    [[ $(stat -c %s "$file") -eq 12441600 ]]
done

sample_resources idle >"$work/resources.tsv" &
sample_pid=$!
sleep 5
kill "$sample_pid" 2>/dev/null || true
wait "$sample_pid" 2>/dev/null || true
sample_pid=
cat "$work/resources.tsv"

for trial in h264:60 h265:64; do
    codec=$(cut -d: -f1 <<<"$trial")
    fps=$(cut -d: -f2 <<<"$trial")
    fuser -s /dev/video1 && exit 66
    printf 'codec=%s requested=%s\n' "$codec" "$fps"
    timeout --kill-after=2s 10s strace -f -y -e trace=ioctl -o "$work/ioctl.log" \
        gst-launch-1.0 -q videotestsrc pattern=smpte num-buffers=6 \
        ! "video/x-raw,format=NV12,width=3840,height=2160,framerate=$fps/1" \
        ! "v4l2$codec"enc ! fakesink
    grep -E '/dev/video1>.*, VIDIOC_S_PARM, .*(_MPLANE).*\) = 0$' "$work/ioctl.log" | tee "$work/parm.log"
    grep -Fq 'V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE' "$work/parm.log"
    grep -Fq 'V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE' "$work/parm.log"
    grep -Eq "/dev/video1>.*, VIDIOC_QBUF," "$work/ioctl.log"
    TIMEFORMAT='wall=%R user=%U sys=%S CPU=%P'
    sample_resources "$codec" >"$work/resources.tsv" &
    sample_pid=$!
    time env GST_TRACERS='latency(flags=pipeline)' GST_DEBUG='GST_TRACER:7' \
        GST_DEBUG_NO_COLOR=1 GST_DEBUG_FILE="$work/latency.log" \
        timeout --kill-after=2s 40s gst-launch-1.0 -e \
        multifilesrc location="$work/input-%02d.nv12" start-index=0 stop-index="$((frames_in_loop - 1))" \
        loop=true num-buffers="$frames" \
        ! rawvideoparse format=nv12 width=3840 height=2160 framerate="$fps/1" \
        ! queue max-size-buffers=1 max-size-bytes=0 max-size-time=0 \
        ! identity sync=true \
        ! "v4l2$codec"enc \
        extra-controls='controls,video_bitrate=(int)18000000,video_peak_bitrate=(int)28000000,video_b_frames=(int)0' \
        ! "${codec}parse" ! checksumsink >"$work/gst.log"
    kill "$sample_pid" 2>/dev/null || true
    wait "$sample_pid" 2>/dev/null || true
    sample_pid=
    awk 'BEGIN {FS="\t"; print "codec\telapsed_s\tmax_cpu_or_gpu_millicelsius\tbattery_status\tnet_battery_microwatts"} {print}' "$work/resources.tsv"
    grep -E '^Got EOS|^Execution ended after' "$work/gst.log"
    awk -v expected="$frames" '$2 ~ /^[a-f0-9]{40}$/ {++count} END {printf "encoded_frames=%d\n",count+0; exit(count!=expected)}' "$work/gst.log"
    sed -nE 's/^.*[[:space:]]latency,.* time=\(guint64\)([0-9]+),.*$/\1/p' "$work/latency.log" | sort -n |
        awk '{count++; values[count]=$1} END {if(count==0) exit 1; printf "source_to_sink_samples=%d p50_ms=%.3f p95_ms=%.3f\n",count,values[int((count+1)*.5)]/1e6,values[int((count+1)*.95)]/1e6}'
done
