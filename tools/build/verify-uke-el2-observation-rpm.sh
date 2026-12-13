#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
export LC_ALL=C
umask 077

if [[ $# != 5 || ! -f $1 || ! -d $2 || ! $4 =~ ^[0-9a-f]{40}$ || -e $5 ]]; then
    echo 'Usage: verify-uke-el2-observation-rpm.sh RPM TRUST_DB ABI SOURCE_COMMIT NEW_DIRECTORY' >&2
    exit 64
fi
rpm=$(realpath -e -- "$1")
trust=$(realpath -e -- "$2")
release=$3
commit=$4
output=$(realpath -m -- "$5")
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
case $release in
    7.3.6-3101-kvm) profile=no-call; flag=ARM64_UKE_EL_ENTRY_TRACE ;;
    7.3.6-3102-kvm) profile=query-only; flag=QCOM_SCM_UKE_EL2_QUERY ;;
    7.3.6-3103-kvm) profile=no-call-diskless; flag=ARM64_UKE_EL_ENTRY_TRACE ;;
    7.3.6-3104-kvm) profile=query-only-diskless; flag=QCOM_SCM_UKE_EL2_QUERY ;;
    *) exit 64 ;;
esac
name="senemos-uke-el2-$profile-build"
relative="usr/share/$name"

signature=$(rpmkeys --dbpath "$trust" --checksig -v "$rpm")
grep -Fi 'key fingerprint: dafc3c5a881fb49c7167ee2d6f772e3d487bd13e: OK' <<< "$signature" >/dev/null
grep -F 'Payload SHA256 digest: OK' <<< "$signature" >/dev/null
test "$(rpm --dbpath "$trust" -qp --qf '%{NAME} %{ARCH}' "$rpm")" = "$name aarch64"
test -z "$(rpm --dbpath "$trust" -qp --scripts --triggers --filetriggers "$rpm")"
rpm --dbpath "$trust" -qpl "$rpm" | awk -v root="/$relative" '
    $0 != root && index($0, root "/") != 1 { bad=1 }
    END { exit(bad || !NR) }
'

mkdir -- "$output"
rpm2cpio "$rpm" | (cd "$output" && cpio --quiet -id --no-absolute-filenames)
cd "$output/$relative"
sha256sum --strict -c SHA256SUMS
test "$(<experiment.commit)" = "$commit"
grep -Fx "CONFIG_$flag=y" config
grep -Fx CONFIG_KVM=y config
grep -Fx CONFIG_MODULE_SIG_FORCE=y config
jq -e --arg profile "$profile" --arg release "$release" '
    .schema_version==1 and .board=="uke" and .soc=="SM7675" and
    .profile==$profile and .kernel_release==$release and
    .parent_copr==11403457 and .firmware_exit_requested==false
' el2-build.json >/dev/null
image_digest=$(sha256sum Image)
grep -Fx "linux_kernel_sha256=${image_digest%% *}" boot-manifest
grep -Fx "userdata_kernel_sha256=${image_digest%% *}" boot-manifest
bash "$here/verify-uke-el2-embedded-initramfs.sh" Image System.map boot-initramfs.cpio.gz "$release"
roots=(linux userdata)
if [[ $profile == *-diskless ]]; then
    roots=(linux)
    test ! -e userdata.img
    grep -Fx CONFIG_INITRAMFS_FORCE=y config
    grep -Fx CONFIG_SCSI_UFS_QCOM=m config
    grep -E '^CONFIG_CMDLINE="rdinit=/init root=PARTLABEL=linux ro ' config
    test -z "$(dd if=linux.img bs=1 skip=44 count=1536 status=none | tr -d '\000')"
fi
for root in "${roots[@]}"; do
    digest=$(sha256sum "$root.img")
    grep -Fx "${root}_image_sha256=${digest%% *}" boot-manifest
done
zstd -dc -- modules.tar.zst | tar -tf - | awk -v root="lib/modules/$release" '
    ($0 != root && index($0, root "/") != 1) || /(^|\/)\.\.(\/|$)/ { bad=1 }
    END { exit(bad || !NR) }
'
printf 'Verified signed %s observation artifacts for %s at %s\n' "$profile" "$release" "$PWD"
