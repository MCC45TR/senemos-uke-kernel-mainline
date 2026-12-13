#!/usr/bin/bash
# Run on the POCO Pad X1 after the signed diagnostic kernel boots.
set -Eeuo pipefail
export LC_ALL=C

release=${1:?Expected diagnostic kernel release}
[[ $EUID == 0 && $release =~ ^7\.3\.5-[0-9]+-unstable$ && $(uname -r) == "$release" ]]
[[ $(</proc/asound/card0/id) == POCOPadX1 ]]
tr '\0' '\n' </sys/firmware/devicetree/base/compatible | grep -Fx xiaomi,uke >/dev/null
config=$(zcat /proc/config.gz)
grep -Fxq 'CONFIG_SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC=y' <<< "$config"
grep -Fxq '# CONFIG_SND_SOC_FS19XX_UKE_QUALIFIED_GAIN is not set' <<< "$config"

lookup=/usr/lib/firmware/$release/qcom/uke${release%-unstable}u/POCO-Pad-X1-tplg.bin
[[ $(readlink "$lookup") == ../sm7675/POCO-Pad-X1-VI-tplg.bin ]]
printf '%s  %s\n' f3c3ecf761afaeaca9b51d455c650b729dada37341ddbdd1e6dfe2764c892769 "$lookup" |
    sha256sum -c --strict

pcm=/proc/asound/card0/pcm1p/sub0/status
snapshot=/sys/kernel/debug/q6apm_uke/vi_snapshot
speakers=(TopLeft TopRight BottomLeft BottomRight)
state='FS19xx Protection State'
enabled='FS19xx DSP Enable State'
prediction='FS19xx DSP Prediction x10'
coil='FS19xx DSP Coil Temperature Q12'
[[ -r $snapshot ]]

ctl() { amixer -c POCOPadX1 cget "name=$1" | sed -n 's/^  : values=//p'; }

read_status() {
    local expected=$1 flags
    [[ $(ctl "$state") == "$expected" ]]
    if [[ $expected == 4 ]]; then
        flags=on,on,on,on
        [[ $(ctl "$enabled") == 4 ]]
    else
        flags=off,off,off,off
        [[ $(<"$pcm") == closed && $(ctl "$enabled") == 0 ]]
    fi
    for name in "${speakers[@]}"; do
        [[ $(ctl "$name Digital Volume") == 223 && $(ctl "$name Speaker Switch") == on ]]
        [[ $(ctl "$name Feedback Converter Status") == "$flags" ]]
    done
}

wait_state() {
    local expected=$1
    for try in {1..32}; do
        [[ $(ctl "$state") == "$expected" ]] && return 0
        sleep .2
    done
    return 1
}

quiet_pcm() {
    awk 'BEGIN {
        split("1031 1291 1663 2081", hz, " ")
        for (i=1;i<=4;i++) phase[i]=8*atan2(1,1)*hz[i]/48000
        for (f=0;f<480000;f++) {
            t=f/48000
            gain=t*2
            if (gain > (10-t)*2) gain=(10-t)*2
            if (gain > 1) gain=1
            for (i=1;i<=4;i++) {
                value=(int(256*gain*sin(phase[i]*f))+65536)%65536
                printf "%c%c",value%256,int(value/256)
            }
        }
    }'
}

read_status 2
[[ $(ctl 'SECONDARY_TDM_RX_0 Audio Mixer MultiMedia2') == on,off ]]
if unexpected=$(timeout --kill-after=1s 2s cat "$snapshot" 2>&1); then
    printf 'Idle capture unexpectedly returned data\n' >&2
    exit 1
fi
[[ $unexpected == *'No data available'* ]]

player=
trap 'if [[ -n $player ]]; then wait "$player" || :; fi' EXIT
(quiet_pcm | timeout --kill-after=1s 13s aplay -q -N -D hw:POCOPadX1,1 -t raw \
    -c 4 -r 48000 -f S16_LE --samples=480000 -) &
player=$!
wait_state 4
read_status 4
printf 'Before capture prediction=%s coil_q12=%s\n' "$(ctl "$prediction")" "$(ctl "$coil")"
receipt=$(timeout --kill-after=1s 8s cat "$snapshot")
printf '%s\n' "$receipt"
read_status 4
printf 'After capture prediction=%s coil_q12=%s\n' "$(ctl "$prediction")" "$(ctl "$coil")"
wait "$player"
player=
wait_state 2
read_status 2
[[ $(< /proc/asound/card0/pcm2c/sub0/status) == closed ]]
printf 'Playback closed. All four amplifiers returned to Ready at gain 223.\n'

# A returned snapshot proves both CLOSE and UNMAP were acknowledged by
# the private port. Report raw variation without inferring calibrated V/I.
awk '
    NR==1 {if (NF!=2 || $1!="frames" || $2 !~ /^[0-9]+$/ || $2<1 || $2>256) exit 1; next}
    {
        if (NF!=3 || $1 !~ /^[0-3]$/ || $1!=NR-2 ||
            $2 !~ /^-?[0-9]+$/ || $3 !~ /^-?[0-9]+$/ ||
            $2+0 < -2147483648 || $3+0 > 2147483647 || $2+0 > $3+0) exit 1
        if ($2+0 < $3+0) varying++
    }
    END {if (NR!=5) exit 1; printf "Raw channels with variation: %d of 4\n", varying}
' <<< "$receipt"
