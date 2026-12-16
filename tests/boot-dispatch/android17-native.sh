#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC-only. Use the private inputs of prepare-android17-native.sh.
set -Eeuo pipefail
umask 077
[[ $# == 9 ]] || {
    echo "Usage: ${0##*/} POLICY_CHECKER KERNEL_TREE CORE_ROOT RAMDISK_JSON JSON_SHA256 ROM_TREE QTEE_OVERLAY GPU_DIR TOUCH_DIR" >&2
    exit 2
}
here=$(cd -- "$(dirname -- "$0")/../../boot/initramfs/android" && pwd)
policy=$(realpath -e -- "$1")
shift
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
prepare() { bash "$here/prepare-android17-native.sh" "$@"; }
refuse() {
    if prepare "$@" "$work/refused" > "$work/refusal.log" 2>&1; then
        echo "Unexpectedly accepted an inconsistent native overlay" >&2
        exit 1
    fi
    [[ ! -e $work/refused && ! -L $work/refused ]]
}
for path in a b; do
    prepare "$@" "$work/$path"
    (cd "$work/$path"; sha256sum --strict --quiet -c SHA256SUMS)
done
root=$work/a
diff -qr "$root" "$work/b"
jq -e '.scope=="private-native-inputs" and .display.module_count==21 and
    .qtee.requires_listeners and .display.android_api==37' "$root/native.json" >/dev/null
[[ -x $root/vendor/bin/qseecomd ]]
(cd "$root/vendor/firmware"; sha256sum --strict --quiet -c "$here/uke-android17-display.sha256")
"$policy" "$root/odm/etc/selinux/precompiled_sepolicy"
if "$policy" "$6/odm/etc/selinux/precompiled_sepolicy" > "$work/prior.log" 2>&1; then exit 1; fi
fc=$root/vendor/etc/selinux/vendor_file_contexts
while read -r sum path; do
    path=/vendor/firmware/$path
    [[ $(matchpathcon -f "$fc" -n "$path") == u:object_r:vendor_uke_display_fw:s0 ]]
    for other in "$path.bak" "${path/./X}" "$path/child"; do
        [[ $(matchpathcon -f "$fc" -n "$other") == u:object_r:vendor_firmware_file:s0 ]]
    done
done < "$here/uke-android17-display.sha256"
mkdir "$work/gpu"
cp "$7"/gen71100_{gmu.bin,sqe.fw,zap.mbn} "$work/gpu/"
printf x >> "$work/gpu/gen71100_zap.mbn"
refuse "${@:1:6}" "$work/gpu" "$8"
grep -Fq gen71100_zap.mbn "$work/refusal.log"
mkdir "$work/tee"
cp "$6/SHA256SUMS" "$work/tee/"
printf x >> "$work/tee/SHA256SUMS"
refuse "${@:1:5}" "$work/tee" "$7" "$8"
grep -Fq /qtee "$work/refusal.log"
echo 'PASS reproducible native inputs, firmware labels and rejection of altered firmware and QTEE inventory'
