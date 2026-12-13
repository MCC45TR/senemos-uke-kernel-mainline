#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Compare raw Image bytes, not AVB-wrapped files. Admission of the Android
# signing chain and physical boot are separate release checks.
set -Eeuo pipefail
export LC_ALL=C
umask 077
here=$(cd -- "$(dirname -- "$0")" && pwd)
export_shared=false
if [[ ${1:-} == --export-shared ]]; then
    export_shared=true
    shift
fi
[[ $# == 7 ]] || {
    echo "Usage: $0 TRUST_DB BOOT_CODEC CORE_RPM SIGNED_SRPM CORE_SHA256 SRPM_SHA256 ANDROID_BOOT" >&2
    echo "       $0 --export-shared TRUST_DB BOOT_CODEC CORE_RPM SIGNED_SRPM CORE_SHA256 SRPM_SHA256 NEW_DIR" >&2
    exit 2
}
trust=$(realpath -e -- "$1")
codec=$(realpath -e -- "$2")
core=$(realpath -e -- "$3")
src=$(realpath -e -- "$4")
[[ -x $codec && -d $trust && -f $core && -f $src ]]
[[ $5 =~ ^[0-9a-f]{64}$ && $6 =~ ^[0-9a-f]{64}$ ]]
key=2204a661ea630a5303500085538797e72a3e4eca
if "$export_shared"; then
    [[ ! -e $7 && ! -L $7 ]]
    output=$(realpath -m -- "$7")
    tmp=$(mktemp -d -- "$output.check.XXXXXXXX")
else
    boot=$(realpath -e -- "$7")
    [[ -f $boot ]]
    tmp=$(mktemp -d)
fi
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
digest() { sha256sum < "$1" | cut -d ' ' -f1; }
[[ $(digest "$core") == "$5" && $(digest "$src") == "$6" ]]
for f in "$core" "$src"; do
    rpmkeys --dbpath "$trust" --checksig --verbose "$f" > signatures
    for part in Header Legacy; do
        grep -Eq "^[[:space:]]+$part OpenPGP .+ signature, key fingerprint: $key: OK$" signatures
    done
done
query() { rpm --dbpath "$trust" -qp --qf "$1" "$2"; }
family=senemos-uke-linux-kernel-mainline-unstable
[[ $(query '%{NAME}.%{ARCH}' "$core") == "$family-core.aarch64" ]]
nvr=$(query '%{NAME}-%{VERSION}-%{RELEASE}' "$src")
[[ $nvr == "$family-$(query '%{VERSION}-%{RELEASE}' "$core")" &&
   $(query '%{SOURCERPM}' "$core") == "$nvr.src.rpm" &&
   $(query '%{SOURCEPACKAGE}' "$src") == 1 ]]
release=$(query '%{VERSION}-%{RELEASE}' "$core")
[[ $release =~ ^([0-9]+\.[0-9]+\.[0-9]+-[0-9]+)\.fc[0-9]+$ ]]
release=${BASH_REMATCH[1]}-unstable
bundle=usr/lib/senemos/kernel-updates/$release
image=usr/lib/modules/$release/vmlinuz
config=usr/lib/modules/$release/config
extra=()
if "$export_shared"; then
    dir=$bundle/shared-signing-input
    alias_dir=usr/share/senemos/uke/$release/unified
    members=(senemos-uke-unified.boot.img unified-boot-manifest.json .config modules.sha256 axion-boot-modules SHA256SUMS)
    for name in "${members[@]}"; do extra+=("./$dir/$name" "./$alias_dir/$name"); done
fi
rpm2cpio "$core" | cpio -idm --quiet --no-absolute-filenames --no-preserve-owner \
    "./$image" "./$config" "./$bundle/manifest" "./$bundle/modules.sha256" "./$bundle/linux.img" "${extra[@]}"
for f in "$image" "$bundle"/{manifest,modules.sha256,linux.img}; do [[ -s $f && ! -L $f ]]; done
bash "$here/verify-image-config.sh" "$image" "$config"
config_sha=$(digest "$config")
if "$export_shared"; then
    for name in "${members[@]}"; do
        for f in "$dir/$name" "$alias_dir/$name"; do
            [[ -f $f && -s $f && ! -L $f ]] || { echo "Missing shared boot input $f" >&2; exit 1; }
        done
        cmp -- "$dir/$name" "$alias_dir/$name"
    done
    (cd "$dir"; sha256sum "${members[@]:0:5}" | cmp - SHA256SUMS)
    boot=$dir/senemos-uke-unified.boot.img
    cmp -- "$boot" "$bundle/linux.img"
    cmp -- "$dir/.config" "$config"
    grep -Fxq 'CONFIG_ANDROID_BINDER_DEVICES="binder,hwbinder,vndbinder"' "$config"
    grep -Fxq CONFIG_ANDROID_BINDERFS=y "$config"
    grep -Fxq CONFIG_ANDROID_BINDER_IPC=y "$config"
    cmp -- "$dir/modules.sha256" "$bundle/modules.sha256"
    [[ -x $dir/axion-boot-modules ]]
fi
android=$(digest "$boot")
"$codec" extract "$bundle/linux.img" fedora.Image
"$codec" extract "$boot" android.Image
cmp -- "$image" fedora.Image
cmp -- "$image" android.Image
kernel=$(digest "$image")
inventory=$(digest "$bundle/modules.sha256")
check() {
    [[ $(grep -c "^$1=" "$bundle/manifest") == 1 ]]
    grep -Fxq "$1=$2" "$bundle/manifest"
}
check kernel_release "$release"
check linux_image_sha256 "$(digest "$bundle/linux.img")"
check linux_kernel_sha256 "$kernel"
check modules_sha256 "$inventory"
if "$export_shared"; then
    jq -se --arg id "$release" --arg boot "$android" --arg image "$kernel" \
        --arg inventory "$inventory" --arg config "$config_sha" \
        --arg helper "$(digest "$dir/axion-boot-modules")" '
        length==1 and (.[0] | .schema_version==1 and .architecture=="aarch64" and .proof_only==true and
            .boot_profile=="systemd-shared-v1" and .release_id==$id and .boot.boot_sha256==$boot and
            .boot.kernel_sha256==$image and .module_inventory_sha256==$inventory and .config_sha256==$config and
            .android_bootstrap.release_id==$id and .android_bootstrap.module_inventory_sha256==$inventory and
            .android_bootstrap.evidence_class=="prelink" and .android_bootstrap.boot_modules_helper_sha256==$helper and
            (.module_certificate_sha256|test("^[a-f0-9]{64}$")) and
            .module_certificate_sha256==.android_bootstrap.module_certificate_sha256)
    ' "$dir/unified-boot-manifest.json" >/dev/null
fi
# The shared path moves on export. Finish the receipt before publishing either
# result so a failed digest cannot turn into an empty jq argument.
[[ $(digest "$boot") == "$android" && $(digest "$core") == "$5" && $(digest "$src") == "$6" ]]
jq -n --arg release "$release" --arg srpm "$nvr.src.rpm" --arg src "$6" \
    --arg core "$5" --arg kernel "$kernel" --arg inventory "$inventory" \
    --arg android "$android" --arg config "$config_sha" \
    '{release:$release,source_rpm:$srpm,srpm_sha256:$src,core_sha256:$core,
      android_boot_sha256:$android,common_image_sha256:$kernel,module_inventory_sha256:$inventory,
      config_sha256:$config,evidence:"offline-image-comparison"}' > receipt.json
if "$export_shared"; then
    mv -T --no-clobber -- "$dir" "$output"
    [[ ! -e $dir ]]
fi
cat receipt.json
