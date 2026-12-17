#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Verify the modular QTEE path in the linked Android payload, independently
# of the diskless probe which has CONFIG_QCOMTEE=y.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 4 && $EUID != 0 && $3 =~ ^[a-f0-9]{64}$ ]] || {
    echo "Usage: $0 RPMDB CORE_RPM CORE_SHA256 LINUX_TREE" >&2
    exit 2
}
repo=$(cd "$(dirname "$0")/../.." && pwd)
db=$(realpath -e "$1")
core=$(realpath -e "$2")
extract=$(realpath -e "$4/scripts/extract-module-sig.pl")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
digest() { sha256sum <"$1" |cut -d' ' -f1; }
[[ $(df -B1 --output=avail .|tail -1) -gt 3221225472 && $(stat -c%s "$core") -le 1073741824 ]]
cp --reflink=auto "$core" core.rpm
[[ $(digest core.rpm) == "$3" ]]
rpmkeys --dbpath "$db" --checksig -v core.rpm >signature
grep -Eq 'OpenPGP .*signature, key fingerprint: [a-fA-F0-9]+: OK$' signature
info=$(rpm --dbpath "$db" -qp --qf '%{NAME} %{ARCH} %{VERSION} %{RELEASE}' core.rpm)
[[ $info =~ ^senemos-uke-linux-kernel-mainline-dev-core\ aarch64\ (7\.3\.[0-9]+)\ ([1-9][0-9]*)\.fc[0-9]+$ ]]
release=${BASH_REMATCH[1]}-${BASH_REMATCH[2]}-unstable
dir=lib/modules/$release
path=kernel/drivers/tee/qcomtee/qcomtee.ko
base=usr/lib/senemos/kernel-updates/$release
cert=usr/share/senemos/uke/$release/module-signing.x509
manifest=$base/shared-signing-input/unified-boot-manifest.json
rpm2cpio core.rpm |cpio -id --quiet --no-absolute-filenames "./$base/linux.img" "./$manifest" \
    "./$cert" "./usr/$dir/config" "./usr/$dir/System.map" "./usr/$dir/$path.zst"
for option in TEE=y QCOM_SCM=y QCOMTEE=m MODULE_SIG_FORCE=y BLK_DEV_BSG=y SCSI_UFS_BSG=y;do
    grep -Fxq "CONFIG_$option" "usr/$dir/config" || { echo "Missing $option" >&2;exit 1; }
done
bash "$repo/tools/build/inspect-embedded-initramfs.sh" "$base/linux.img" "usr/$dir/System.map" embedded
read_one() {
    [[ $(grep -Fxc "$2" "$1.list") == 1 ]]
    cpio --quiet -i --to-stdout "$2" <"$1"
}
gzip -dc embedded/initramfs.cpio.gz >outer
cpio --quiet -it <outer >outer.list
read_one outer usr/lib/uke-shared-android/first-stage.cpio.gz >first.gz
jq -e --slurpfile boot embedded/receipt.json --arg release "$release" \
    --arg cert "$(digest "$cert")" --arg payload "$(digest first.gz)" --arg config "$(digest "usr/$dir/config")" '
    .boot==$boot[0] and .release_id==$release and .config_sha256==$config and
    .module_certificate_sha256==$cert and (.android_bootstrap |
    .profile_id=="penguin-uke-senemos" and .release_id==$release and
    .module_certificate_sha256==$cert and .payload_sha256==$payload)' "$manifest" >/dev/null
gzip -dc first.gz >inner
cpio --quiet -it <inner >inner.list
read_one inner "$dir/modules.load" >load
[[ $(grep -Fxc "$path" load) == 1 ]]
read_one inner "$dir/$path" >qcomtee.ko
zstd -dc "usr/$dir/$path.zst" |cmp - qcomtee.ko
[[ $(modinfo -F vermagic qcomtee.ko) == "$release "* ]]
modinfo -F alias qcomtee.ko |grep -Fx platform:qcomtee >/dev/null
openssl x509 -inform DER -in "$cert" -out cert.pem
perl "$extract" -0 qcomtee.ko >body 2>extract.log
perl "$extract" -s qcomtee.ko >signature.der 2>>extract.log
verify() {
    openssl cms -verify -binary -inform DER -in signature.der -content "$1" \
        -certfile cert.pem -nointern -noverify -out /dev/null 2>verify.log
}
verify body
cp body altered
printf X >>altered
if verify altered;then echo 'Accepted modified QTEE module body' >&2;exit 1;fi
echo "PASS $release embedded QTEE module, RPM match, platform alias, signature and changed-body rejection"
