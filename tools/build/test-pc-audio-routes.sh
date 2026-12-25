#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Run on an already verified RPM extraction. The topology compiler sees
# the graph alone. Its external stream names come from the LPASS module.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 2 && $EUID != 0 && $2 =~ ^7[.]3[.]8-[0-9]+-unstable$ ]]
root=$(realpath -e -- "$1")
firmware=$root/usr/lib/firmware/$2/qcom
driver=$root/usr/lib/modules/$2/kernel/sound/soc/qcom/qdsp6/snd-q6dsp-common.ko.zst
prefix=POCO-Pad-X1
lookup=$firmware/uke7.3.5-13u/$prefix-tplg.bin
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"

# Use the same verified ARM64 tools as the other offline driver checks.
arm=$SENEMOS_ARM64_ROOT
db=$arm/usr/lib/sysimage/rpm
[[ -x $SENEMOS_QEMU && $SENEMOS_QEMU_SHA256 =~ ^[a-f0-9]{64}$ ]]
[[ $(sha256sum <"$SENEMOS_QEMU" |cut -d' ' -f1) == "$SENEMOS_QEMU_SHA256" ]]
fingerprint=$(<"$arm/.senemos-ready")
[[ $(sha256sum <"$db/rpmdb.sqlite" |cut -d' ' -f1) == "$fingerprint" ]]
decoder=/usr/bin/alsatplg
hash=$(rpm --dbpath "$db" -qf "$decoder" --qf '[%{FILENAMES} %{FILEDIGESTS}\n]' |
       awk -v path="$decoder" '$1==path {print $2}')
[[ $hash =~ ^[a-f0-9]{64}$ && $hash == "$(sha256sum <"$arm$decoder" |cut -d' ' -f1)" ]]
[[ $(readlink -- "$lookup") == "../sm7675/$prefix-VI-tplg.bin" ]]
[[ -f $driver && ! -L $driver ]]
zstd -qdc -- "$driver" >driver.ko
readelf -p .rodata driver.ko |sed -nE 's/^ *\[ *[a-f0-9]+\]  //p' >streams
for graph in normal VI HDMI;do
    suffix=-$graph
    if [[ $graph == normal ]];then suffix=;fi
    blob=$firmware/sm7675/$prefix$suffix-tplg.bin
    [[ -s $blob && ! -L $blob && $(realpath -e "$blob") == "$blob" ]]
    timeout 20 "$SENEMOS_QEMU" -L "$arm" "$arm$decoder" -d "$blob" -o "$graph.conf"
    awk -F"'" '/^SectionGraph[. {]/ {graph=1}
        graph && /^}/ {graph=0}
        graph && NF==3 && $2 ~ /, / {print $2}' "$graph.conf" >"$graph"
done
[[ $(sha256sum <"$db/rpmdb.sqlite" |cut -d' ' -f1) == "$fingerprint" ]]

once() { [[ $(grep -Fxc -- "$2" "$1") == 1 ]]; }
verify() {
    local graph stream
    for stream in 'Secondary TDM0 Playback' 'DISPLAY_PORT_RX_0 Playback' 'TX_CODEC_DMA_TX_3 Capture';do
        once streams "$stream" || return 1
    done
    for graph in HDMI normal VI;do
        once "$graph" 'DISPLAY_PORT_RX_0 Playback, , dp.sink' || return 1
    done
    for graph in normal VI;do
        once "$graph" 'Secondary TDM0 Playback, , spk.sink' || return 1
        once "$graph" 'mic.source, , TX_CODEC_DMA_TX_3 Capture' || return 1
        once "$graph" 'SECONDARY_TDM_RX_0 Audio Mixer, MultiMedia2, spk.converter' || return 1
        once "$graph" 'SECONDARY_TDM_RX_0 Audio Mixer, MultiMedia4, offload.converter' || return 1
        once "$graph" 'spk.fs.rx, , spk.mfc' || return 1
        once "$graph" 'spk.sink, , spk.fs.rx' || return 1
    done
    once normal 'spk.fs.tx, , spk.vi.source' || return 1
    once VI 'spk.vi.split, , spk.vi.source' || return 1
    once VI 'spk.fs.tx, , spk.vi.split' || return 1
    once VI 'spk.vi.read, , spk.vi.split' || return 1
}
verify
cases=0
refuse() {
    cp "$1" saved
    sed -i "$2" "$1"
    if verify;then echo "Unexpected audio graph acceptance for $1" >&2;exit 1;fi
    mv saved "$1"
    (( ++cases ))
}
refuse streams '/^Secondary TDM0 Playback$/d'
refuse streams '/^DISPLAY_PORT_RX_0 Playback$/d'
refuse streams '/^TX_CODEC_DMA_TX_3 Capture$/d'
refuse HDMI '/^DISPLAY_PORT_RX_0 Playback,/d'
refuse normal '/^spk[.]fs[.]tx,/d'
refuse VI '/^spk[.]vi[.]read,/d'
refuse VI '/^spk[.]vi[.]split,/p'
refuse VI '/^mic[.]source,/d'
refuse VI '/MultiMedia4,/d'
verify
echo "PASS three LPASS stream names, three ALSA graphs and $cases negative audio checks"
