#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Add the OSS driver updates to the cumulative Uke source build.
set -Eeuo pipefail
export LC_ALL=C
unset TAR_OPTIONS XZ_OPT XZ_DEFAULTS
[[ $# == 3 ]] || { echo "Usage: $0 PARENT_SPEC SOURCES NEW_SPEC" >&2;exit 2; }
repo=$(cd -- "$(dirname -- "$0")/../../.." && pwd -P)
name=uke-oss-runtime-738
sources=$(realpath -e -- "$2")
[[ -f $1 && -d $sources && ! -e $3 && ! -L $3 ]]
[[ ! -e $sources/$name.tar.xz && ! -L $sources/$name.tar.xz ]]
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
(
    cd "$repo/kernel/patches/platform/$name"
    sha256sum -c --strict SHA256SUMS
    { echo SHA256SUMS; cut -c67- SHA256SUMS; } | sort >"$tmp/expected"
    find . -mindepth 1 -printf '%P\n' | sort | cmp - "$tmp/expected"
    [[ -z $(find . -mindepth 1 ! -type f -print -quit) ]]
)
tar --sort=name --owner=0 --group=0 --numeric-owner --mtime=@0 --mode='u+rwX,go+rX,go-w' \
    -C "$repo/kernel/patches/platform" -cJf "$tmp/$name.tar.xz" "$name"
sha=$(sha256sum <"$tmp/$name.tar.xz" | cut -d ' ' -f1)
awk -v sha="$sha" -v name="$name" '
    /^Source655:/ || /uke-oss-runtime-738|oss_runtime_assets/ {exit 1}
    /^Source654: uke-compressed-geometry-738.tar.xz$/ {
        print; print "Source655: " name ".tar.xz"; source++; next
    }
    /^tar -xJf "%\{SOURCE654\}" -C "\$PWD\/native-generated"$/ {
        print
        print "oss_runtime_assets=$PWD/native-generated/" name
        print "echo " sha " \"%{SOURCE655}\" | sha256sum -c --strict"
        print "tar -xJf \"%{SOURCE655}\" -C \"$PWD/native-generated\""
        stage++; next
    }
    /bash "\$audio_compressed_map\/with-compressed-map.sh"/ {map++}
    /bash "\$mipps_assets\/with-mipps.sh"/ {
        if (map != 1) exit 1
        print
        print "        bash \"$oss_runtime_assets/with-runtime.sh\" \"$PWD\" \\"; wrapper++; next
    }
    /^bash "\$mipps_assets\/check-linked.sh"/ {
        print
        print "grep -aFq \"EVA HFI event\" \"%{_uke_out}/drivers/media/platform/qcom/sm7675-eva.ko\""
        print "grep -aFq \"parmtype=uke_ss_link_pm:bool\" \"%{_uke_out}/drivers/usb/dwc3/dwc3.ko\""
        print "llvm-nm --defined-only \"%{_uke_out}/sound/soc/qcom/qdsp6/q6apm-dai.o\" | grep -w q6apm_compr_drain_work"
        print "llvm-nm --undefined-only \"%{_uke_out}/drivers/media/platform/qcom/iris/iris_vb2.o\" | grep -w v4l2_m2m_buf_remove_by_buf"
        print "llvm-nm --defined-only \"%{_uke_out}/drivers/media/platform/qcom/iris/iris_venc.o\" | grep -w iris_venc_raw_geometry"
        print "grep -Fxq CONFIG_HID_XIAOMI=y \"%{_uke_out}/.config\""
        print "llvm-nm --defined-only \"%{_uke_out}/drivers/hid/hid-xiaomi.o\" | grep -w xiaomi_focus_event"
        print "llvm-nm --defined-only \"%{_uke_out}/drivers/power/supply/qcom_battmgr.o\" | grep -w uke_oem_charge_pump_snapshot_show"
        print "llvm-nm --defined-only \"%{_uke_out}/drivers/power/supply/qcom_battmgr.o\" | grep -w uke_oem_fg1_snapshot_show"
        linked++; next
    }
    /[.]publication [+=]+ \{compressed_geometry_archive_sha256:/ {
        print
        print "    | .publication += {oss_runtime_archive_sha256:\"" sha "\"}"
        receipt++; next
    }
    {print}
    END {if(source!=1 || stage!=1 || wrapper!=1 || receipt!=1 || linked!=1) exit 1}
' "$1" >"$tmp/spec"
install -m644 "$tmp/$name.tar.xz" "$sources/"
install -m644 "$tmp/spec" "$3"
