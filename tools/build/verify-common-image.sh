#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Compare raw Image bytes, not AVB-wrapped files. Admission of the Android
# signing chain and physical boot are separate release checks.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 7 ]] || {
    echo "Usage: $0 TRUST_DB BOOT_CODEC CORE_RPM SIGNED_SRPM CORE_SHA256 SRPM_SHA256 ANDROID_BOOT" >&2
    exit 2
}
trust=$(realpath -e -- "$1")
codec=$(realpath -e -- "$2")
core=$(realpath -e -- "$3")
src=$(realpath -e -- "$4")
boot=$(realpath -e -- "$7")
[[ -x $codec && -d $trust && -f $core && -f $src && -f $boot ]]
[[ $5 =~ ^[0-9a-f]{64}$ && $6 =~ ^[0-9a-f]{64}$ ]]
key=2204a661ea630a5303500085538797e72a3e4eca
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
digest() { sha256sum < "$1" | cut -d ' ' -f1; }
[[ $(digest "$core") == "$5" && $(digest "$src") == "$6" ]]
for f in "$core" "$src"; do
    rpmkeys --dbpath "$trust" --checksig --verbose "$f" > signatures
    grep -Fq "key fingerprint: $key: OK" signatures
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
rpm2cpio "$core" | cpio -idm --quiet --no-absolute-filenames --no-preserve-owner \
    "./$image" "./$bundle/manifest" "./$bundle/modules.sha256" "./$bundle/linux.img"
for f in "$image" "$bundle"/{manifest,modules.sha256,linux.img}; do [[ -s $f && ! -L $f ]]; done
"$codec" extract "$bundle/linux.img" fedora.Image
"$codec" extract "$boot" android.Image
cmp -- "$image" fedora.Image
cmp -- "$image" android.Image
[[ $(od -An -tx1 -j56 -N4 "$image" | tr -d ' \n') == 41524d64 ]]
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
jq -n --arg release "$release" --arg srpm "$nvr.src.rpm" --arg src "$6" \
    --arg core "$5" --arg kernel "$kernel" --arg inventory "$inventory" \
    --arg android "$(digest "$boot")" \
    '{release:$release,source_rpm:$srpm,srpm_sha256:$src,core_sha256:$core,
      android_boot_sha256:$android,common_image_sha256:$kernel,module_inventory_sha256:$inventory,
      evidence:"offline-image-comparison"}'
