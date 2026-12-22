#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Install an independent UCM lookup for the DP-capable card. The original
# board and firmware aliases must continue to work on the other boot slot.
set -euo pipefail
export LC_ALL=C
root=${1:?missing buildroot}/usr/share/alsa/ucm2
base=$root/Qualcomm/${2:?missing base UCM driver}
name=uke7_3_9-65u
target=$root/Qualcomm/$name
test "$2" = uke7_3_5-13u
test -f "$base/POCO-Pad-X1.conf"
test ! -e "$target"
grep -Fq 'SectionUseCase."HiFiSurround71"' "$base/POCO-Pad-X1.conf"
install -d "$target" "$root/conf.d/$name"
install -m644 "$base/POCO-Pad-X1.conf" "$target/"
for channels in 6 8; do
    case $channels in
        6) id=51; layout=5.1;;
        8) id=71; layout=7.1;;
    esac
    file=DP-Surround$id.conf
    awk -v n="$channels" '
        /^SectionDevice\."HDMI1"/ {dp=1}
        dp && $1=="PlaybackChannels" && $2=="2" {sub(/2$/, n); changed++}
        {print}
        END {if (changed!=1) exit 1}
    ' "$base/Speaker-HiFi.conf" >"$target/$file"
    chmod 644 "$target/$file"
    sed "s/PlaybackChannels $channels$/PlaybackChannels 2/" "$target/$file" |
        cmp - "$base/Speaker-HiFi.conf"
    cat >>"$target/POCO-Pad-X1.conf" <<PROFILE

SectionUseCase."HiFiDisplayPort$id" {
    File "/Qualcomm/$name/$file"
    Comment "DisplayPort $layout LPCM at 48 kHz"
}
PROFILE
done
ln -s "../../Qualcomm/$name/POCO-Pad-X1.conf" "$root/conf.d/$name/POCO-Pad-X1.conf"
cmp "$root/conf.d/$name/POCO-Pad-X1.conf" "$target/POCO-Pad-X1.conf"
