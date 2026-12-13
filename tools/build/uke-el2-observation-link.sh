#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail

tree=$1 out=$2 jobs=$3
shift 3
release_args=("$@")
test "${release_args[0]}" = "LOCALVERSION=-${SENEMOS_PUBLICATION_ABI#*-}"
patch=${UKE_EL2_PATCH:?}
flag=${UKE_EL2_FLAG:?}
expected_marker=${UKE_EL2_EXPECTED_MARKER:?}
excluded_marker=${UKE_EL2_EXCLUDED_MARKER:?}
case $flag in ARM64_UKE_EL_ENTRY_TRACE|QCOM_SCM_UKE_EL2_QUERY) ;; *) exit 64 ;; esac
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
test -s "$out/Module.symvers" && test -s "$out/modules.order"
test -s "$out/certs/signing_key.pem" && test -s "$out/certs/signing_key.x509"
test ! -e "$out/uke-el2-link.sha256"
cd "$tree"
git apply --check --whitespace=error "$patch"

work=$(mktemp -d "$out/.uke-el2-link.XXXXXXXX")
applied=0
cleanup() {
    local status=$?
    trap - EXIT
    if (( applied )); then git apply --reverse --whitespace=error "$patch" || status=66; fi
    if (( status != 0 )); then
        cp -- "$work/baseline.config" "$out/.config" || status=66
        if [[ -e $work/baseline-initramfs.cpio.gz ]]; then
            cp -- "$work/baseline-initramfs.cpio.gz" "$out/boot-initramfs.cpio.gz" || status=66
        fi
    fi
    rm -rf -- "$work"
    exit "$status"
}
cp -- "$out/.config" "$work/baseline.config"
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

module_inventory() {
    (
        cd "$out"
        sha256sum -- Module.symvers modules.order certs/signing_key.x509
        while IFS= read -r module; do
            [[ -n $module && $module != /* && /$module/ != */../* && $module == *.o ]]
            sha256sum -- "${module%.o}.ko"
        done < modules.order
    )
}

module_inventory > "$work/modules.before"
git apply --whitespace=error "$patch"
applied=1
if grep -Eq "^(# )?CONFIG_${flag}([= ]|$)" "$work/baseline.config"; then
    echo 'The source profile was already present before the isolated link' >&2
    exit 65
fi
bash scripts/config --file "$out/.config" --enable "$flag"
cp -- "$work/baseline.config" "$work/expected.config"
if [[ $UKE_EL2_PROFILE == *-diskless ]]; then
    for required in CMDLINE_FORCE=y INITRAMFS_FORCE=y SCSI_UFS_QCOM=m DRM_SIMPLEDRM=y; do
        grep -Fx "CONFIG_$required" "$work/baseline.config"
    done
    bash "$here/make-uke-el2-entry-initramfs.sh" "$out/usr/gen_init_cpio" \
        "$here/../../boot/initramfs/uke-el2-entry-init.cpp" "$work" "$UKE_EL2_PROFILE"
    cp -- "$out/boot-initramfs.cpio.gz" "$work/baseline-initramfs.cpio.gz"
    install -m0644 "$work/boot-initramfs.cpio.gz" "$out/boot-initramfs.cpio.gz"
    # Keep the ABL root selector's required fields. The forced initramfs
    # supplies /init, never starts a root mount and carries no UFS driver.
    cmdline='rdinit=/init root=PARTLABEL=linux ro rootfstype=ext4,f2fs,xfs,btrfs console=tty0 console=ttyAMA0 fbcon=map:0 fbcon=font:TER16x32 consoleblank=0 loglevel=1 panic=0 regulator_ignore_unused clk_ignore_unused pd_ignore_unused msm.separate_gpu_kms=1 pm_debug_messages'
    for config in "$out/.config" "$work/expected.config"; do
        bash scripts/config --file "$config" --set-str CMDLINE "$cmdline"
    done
fi
make O="$out" "${release_args[@]}" olddefconfig
test "$(grep -Fxc "CONFIG_$flag=y" "$out/.config")" = 1
grep -Fvx "CONFIG_$flag=y" "$out/.config" > "$work/projected.config"
cmp -- "$work/expected.config" "$work/projected.config"

# Re-run module modpost and prove the exact signed-module inputs remain valid.
make O="$out" "${release_args[@]}" -j"$jobs" Image modules
module_inventory > "$work/modules.after"
cmp -- "$work/modules.before" "$work/modules.after"
strings "$out/arch/arm64/boot/Image" > "$work/image.strings"
grep -F "$expected_marker" "$work/image.strings" >/dev/null
if grep -F "$excluded_marker" "$work/image.strings" >/dev/null; then
    echo 'An unexpected Uke firmware observation is present' >&2
    exit 65
fi
(cd "$out" && sha256sum -- .config Module.symvers certs/signing_key.x509 \
    arch/arm64/boot/Image) > "$work/receipt"
mv -- "$work/receipt" "$out/uke-el2-link.sha256"
