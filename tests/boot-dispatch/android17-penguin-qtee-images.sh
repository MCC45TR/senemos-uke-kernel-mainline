#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Build disposable ext4 files from the offline Android transport.
# The images use a reference HIDL library and must never be deployed.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 4 ]] || { echo "Usage: $0 GUEST STORAGE PRODUCT_OUT ANDROID_ROOT" >&2;exit 2; }
here=$(cd "$(dirname "$0")/../../boot/android17/penguin" && pwd)
guest=$(realpath -e "$1")
storage=$(realpath -e "$2")
product=$(realpath -e "$3")
android=$(realpath -e "$4")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
(( $(df -B1 --output=avail .|tail -1) > 2147483648 ))
(cd "$storage";sha256sum --strict --quiet -c SHA256SUMS)
(cd "$product";sha256sum --strict --quiet -c graphics.sha256)
cp -a --reflink=auto "$guest"/{vendor,odm} .
for part in system system_ext product;do
    mkdir -p "$part/etc/selinux"
    cp "$guest/$part/etc/selinux/"*_sepolicy_and_mapping.sha256 "$part/etc/selinux/"
done
# Storage includes the historical kernel init. Keep the reviewed version
# from the guest with its firmware path and module ordering.
cp -Rn "$storage"/{vendor,odm} .
# Use the staged device manifest and the pinned Xiaomi prebuilt. The
# generated vendor manifest is only available after the full vendor build.
manifest=vendor/etc/vintf/manifest.xml
keymint=vendor/etc/vintf/manifest/android.hardware.security.keymint-service-qti.xml
install -Dm644 "$android/device/uke/senemos/manifest.xml" "$manifest"
mkdir -p "${keymint%/*}"
git --no-replace-objects --git-dir="$android/.repo/projects/vendor/xiaomi/sm8635-common.git" \
    show "d4bf71b32fc8e82fbe6ee2dcbbdd4272f1036154:proprietary/$keymint" >"$keymint"
echo "6edd7ae3f45424b9c96f714889efc2affefd48d37492fa326994f138edf898c2  $keymint" |sha256sum --strict --quiet -c -
composer=vendor/apex/com.android.hardware.graphics.composer.drm_hwcomposer.apex
install -Dm644 "$product/$composer" "$composer"
debugfs -R 'cat /system/etc/selinux/plat_file_contexts' "$guest/system.img" >plat 2>log
[[ -s plat ]]
cat plat vendor/etc/selinux/vendor_file_contexts odm/etc/selinux/odm_file_contexts >contexts
for part in vendor odm;do
    truncate -s 48M "$part.img"
    mkfs.ext4 -qF -b4096 -L "$part" "$part.img"
    e2fsdroid -e -a "/$part" -T 1672531200 -S contexts -f "$part" "$part.img" >log 2>&1
done
verify=(bash "$here/verify-storage.sh" --qtee .)
"${verify[@]}" >raw.json
jq -e --arg manifest "$manifest" --arg keymint "$keymint" '(.qtee_files | length)==39 and
    .qtee_files[$manifest].selinux_type=="vendor_configs_file" and
    .qtee_files[$keymint].sha256=="6edd7ae3f45424b9c96f714889efc2affefd48d37492fa326994f138edf898c2" and
    .qtee_files["vendor/bin/qseecomd"].selinux_type=="tee_exec" and
    .qtee_files["vendor/bin/hw/android.hardware.security.keymint-service-qti"].mode=="0755" and
    .qtee_files["vendor/lib64/librpmb.so"].uid==0 and
    .qtee_files["odm/etc/selinux/precompiled_sepolicy"].selinux_type=="sepolicy_file"' raw.json >/dev/null
for part in vendor odm;do
    mv "$part.img" "$part.raw"
    img2simg "$part.raw" "$part.img"
done
"${verify[@]}" >sparse.json
jq -e --slurpfile r raw.json '.qtee_files==$r[0].qtee_files and
    .build_files_sha256["vendor.img"]!=$r[0].build_files_sha256["vendor.img"] and
    .build_files_sha256["odm.img"]!=$r[0].build_files_sha256["odm.img"]' sparse.json >/dev/null
for part in vendor odm;do mv "$part.raw" "$part.img";done
reject() {
    local part=$1 command=$2 message=$3
    cp --sparse=always --reflink=auto "$part.img" original
    debugfs -w -R "$command" "$part.img" >log 2>&1
    if "${verify[@]}" >report 2>failure;then echo "Accepted $command" >&2;exit 1;fi
    [[ ! -s report ]]
    grep -Fq "$message" failure || { cat failure >&2;exit 1; }
    mv original "$part.img"
}
reject vendor 'sif /bin/qseecomd gid 0' 'wrong owner for vendor/bin/qseecomd'
reject vendor 'sif /bin/hw/android.hardware.security.keymint-service-qti mode 0100644' 'wrong mode for vendor/bin/hw/android.hardware.security.keymint-service-qti'
reject vendor 'ea_set /bin/qseecomd security.selinux u:object_r:vendor_file:s0' 'wrong label for vendor/bin/qseecomd'
reject vendor 'rm /lib64/librpmb.so' 'cannot read vendor/lib64/librpmb.so'
reject vendor 'sif /lib64/libqcomtee.so size 32' 'packaged bytes differ for vendor/lib64/libqcomtee.so'
reject vendor "rm /${keymint#vendor/}" "cannot read $keymint"
reject vendor 'sif /etc/vintf/manifest.xml size 32' "packaged bytes differ for $manifest"
reject_instance() {
    local file=$1 change=$2 edit=$3
    sed -i.orig "$edit" "$file"
    if "${verify[@]}" >report 2>failure;then echo "Accepted invalid $change" >&2;exit 1;fi
    grep -Fq "missing or conflicting VINTF $change" failure || { cat failure >&2;exit 1; }
    mv "$file.orig" "$file"
}
reject_instance "$manifest" IGatekeeper 's|IGatekeeper/default|IGatekeeper/other|'
reject_instance "$manifest" IGatekeeper '/IGatekeeper\/default/p'
reject_instance "$keymint" IKeyMintDevice 's|<version>3</version>|<version>2</version>|g'
for change in IKeyMintDevice ISecureClock ISharedSecret IRemotelyProvisionedComponent;do
    reject_instance "$keymint" "$change" "s|$change/default|$change/other|"
done
reject odm 'sif /etc/selinux/precompiled_sepolicy size 32' 'packaged bytes differ for odm/etc/selinux/precompiled_sepolicy'
reject odm 'sif /etc/ueventd.rc size 32' 'packaged bytes differ for odm/etc/ueventd.rc'
reject odm 'sif /etc/build.prop mode 0100644' 'wrong mode for odm/etc/build.prop'
"${verify[@]}" | cmp - raw.json
echo 'PASS raw and sparse PenguinOS QTEE files, owner, mode, labels and payload rejection'
