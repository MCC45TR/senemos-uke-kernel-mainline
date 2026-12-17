#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Keep test signatures and disposable inputs local.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 6 ]] || { echo "Usage: $0 GEN_INIT_CPIO INSPECTOR DEV MODULE_TREE PRODUCT_OUT FSTAB" >&2;exit 2; }
here=$(cd "$(dirname "$0")/../../boot/android17/penguin" && pwd)
args=()
for arg in "$@";do args+=("$(realpath -e "$arg")");done
work=$(mktemp -d /dev/shm/uke-packed.XXXXXXXX)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
reject() {
    if "$@" >refusal 2>&1;then echo "Unexpected archive acceptance" >&2;exit 1;fi
    [[ ! -e refused && ! -L refused ]]
}
openssl genrsa -out guest.pem 2048 2>/dev/null
avbtool make_vbmeta_image --key guest.pem --algorithm SHA256_RSA2048 --output child.img
rm guest.pem
for run in first second;do
    bash "$here/first-stage.sh" "${args[@]}" child.img "$run"
    (cd "$run";sha256sum --strict --quiet -c SHA256SUMS)
done
diff -qr first second
bash "$here/first-stage.sh" --payload-only "${args[@]}" unbound
cmp first/first-stage.cpio.gz unbound/first-stage.cpio.gz
[[ ! -e unbound/manifest ]]
jq -e '.evidence_class=="local-payload" and (has("vbmeta_system_sha256") | not)' \
    unbound/android-ramdisk.json >/dev/null
reject bash "$here/first-stage.sh" "${args[@]}" child.img first
verify=("${args[1]}" --verify-dualboot-android first/manifest)
cp child.img altered.img
printf X |dd of=altered.img bs=1 seek=64 conv=notrunc status=none
reject "${verify[@]}" first/first-stage.cpio.gz altered.img
grep -Fq 'vbmeta_system does not match' refusal
cp first/first-stage.cpio.gz altered.gz
chmod u+w altered.gz
printf X |dd of=altered.gz bs=1 seek=0 conv=notrunc status=none
reject "${verify[@]}" altered.gz child.img
grep -Fq 'SHA-256' refusal
cp -r "${args[3]}" modules
args[3]=$PWD/modules
# Regenerate the top inventory so these refusals exercise content checks.
mutate() {
    (cd modules;find . -type f ! -name SHA256SUMS -print0 |sort -z|xargs -0 sha256sum >SHA256SUMS)
    reject bash "$here/first-stage.sh" "${args[@]}" child.img refused
}
root=modules/first_stage_ramdisk/lib/modules/$(<"${args[2]}/kernel.release")
mkdir "$root/unexpected"
mutate
rmdir "$root/unexpected"
ln -s modules.load "$root/duplicate"
mutate
unlink "$root/duplicate"
cp "$root/modules.options" original
: >"$root/modules.options"
mutate
cp original "$root/modules.options"
if grep -Fxq 'boot_profile=penguin-standalone-v4' modules/senemos.txt;then
    cp "$root/modules.load" early
    tail -3 early |cmp - <(printf '%s\n' kernel/drivers/nvmem/nvmem_qcom-spmi-sdam.ko \
        kernel/drivers/power/reset/nvmem-reboot-mode.ko kernel/drivers/power/reset/qcom-pon.ko)
    for pos in 36 37 38;do
        sed "${pos}d" early >"$root/modules.load"
        mutate
    done
    awk 'NR==36 {provider=$0;next} {print} NR==37 {print provider}' early >"$root/modules.load"
    mutate
    cp early "$root/modules.load"
    echo 'PASS missing PMIC parent, missing reboot drivers and reversed provider order rejected'
fi
printf X >>"$root/kernel/drivers/soc/qcom/qcom_ice.ko"
mutate
echo 'PASS repeatable PenguinOS archive and refusal of collision, corrupt inputs, unexpected paths and changed ICE'
