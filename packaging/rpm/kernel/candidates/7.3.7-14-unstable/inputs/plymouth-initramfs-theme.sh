#!/usr/bin/bash
# SPDX-License-Identifier: MIT
set -euo pipefail
export LC_ALL=C

if [[ $# -ne 3 || ( $1 != install && $1 != verify && $1 != build ) ]]; then
    printf 'Usage: %s install|verify VERIFIED_RPM_TREE INITRAMFS_TREE\n       %s build VERIFIED_RPM BOOT_USERSPACE\n' "$0" "$0" >&2
    exit 64
fi

if [[ $1 == build ]]; then
    rpm_path=$(realpath -e -- "$2")
    userspace=$(realpath -e -- "$3")
    [[ -s $userspace/base-files.sha256 && -s $userspace/build-rpms.tsv && -d $userspace/licenses ]]
    [[ $(rpm -qp --qf '%{NAME}/%{ARCH}' "$rpm_path") == uke-core-meta/aarch64 ]]
    (cd "$userspace"; sha256sum --check --strict --quiet base-files.sha256)
    workspace=$(mktemp -d)
    trap 'find "$workspace" -depth -delete' EXIT
    rpm2cpio "$rpm_path" | (cd "$workspace"; cpio -idm --quiet --no-absolute-filenames --no-preserve-owner \
        './usr/lib64/plymouth/uke-physical.so' './usr/share/plymouth/themes/senemos-uke/*' \
        './usr/lib/systemd/system/*plymouth*' './usr/lib/systemd/system/service.d/50-uke-boot-failure.conf' \
        './usr/share/locale/*/LC_MESSAGES/uke-plymouth.mo' './usr/share/licenses/uke-plymonth/*')
    bash "$0" install "$workspace" "$userspace/base"
    for license in "$workspace"/usr/share/licenses/uke-plymonth/*; do
        install -Dm644 -- "$license" "$userspace/licenses/uke-core-meta/${license#"$workspace/"}"
    done
    rpm -qp --qf '%{NAME}\t%{VERSION}-%{RELEASE}\t%{ARCH}\t%{SOURCERPM}\t%{LICENSE}\n' "$rpm_path" >>"$userspace/build-rpms.tsv"
    (cd "$userspace"; find base licenses -type f -print0 | sort -z | xargs -0 sha256sum) >"$userspace/base-files.sha256"
    (cd "$userspace"; sha256sum --check --strict --quiet base-files.sha256)
    exit 0
fi

action=$1
source_root=$(realpath -e -- "$2")
initramfs=$(realpath -e -- "$3")
[[ $source_root != "$initramfs" && $source_root != / && $initramfs != / ]]
theme=usr/share/plymouth/themes/senemos-uke
plugin=usr/lib64/plymouth/uke-physical.so
units=usr/lib/systemd/system
locale=usr/share/locale
files=(
    "$plugin" "$theme"/{senemos-uke.plymouth,fedora-logo.png,xiaomi-logo.png,poco-logo.png}
    "$units/plymouth-start.service.d/50-uke-theme.conf"
    "$units/service.d/50-uke-boot-failure.conf"
    "$units/uke-plymouth-failure@.service"
    "$units/uke-plymouth-failure@.service.d/99-uke-failure-no-recursion.conf"
)
shopt -s nullglob
catalogs=("$source_root/$locale"/*/LC_MESSAGES/uke-plymouth.mo)
((${#catalogs[@]} > 0))
for catalog in "${catalogs[@]}"; do
    files+=("${catalog#"$source_root/"}")
done

grep -Fxq 'Theme=senemos-uke' "$initramfs/etc/plymouth/plymouthd.conf"
[[ -s $initramfs/usr/bin/plymouthd && -s $initramfs/usr/bin/plymouth ]]
for file in "${files[@]}"; do
    [[ -s $source_root/$file && ! -L $source_root/$file ]]
    [[ $(realpath -e -- "$source_root/$file") == "$source_root/"* ]]
    [[ $(realpath -m -- "$initramfs/$file") == "$initramfs/"* && ! -L $initramfs/$file ]]
done

if [[ $action == install ]]; then
    # The retained early loader already carries the old plugin's dependencies.
    # Require the replacement to stay within that existing library set.
    needed() { readelf -d "$1" | sed -n 's/.*Shared library: \[\([^]]*\)\].*/\1/p' | sort -u; }
    [[ -s $initramfs/$plugin ]]
    readelf -h "$source_root/$plugin" | grep -q 'Machine:.*AArch64'
    if [[ -n $(comm -23 <(needed "$source_root/$plugin") <(needed "$initramfs/$plugin")) ]]; then
        printf '%s\n' 'Plymouth plugin requires libraries beyond the retained early runtime.' >&2
        exit 1
    fi
    for file in "${files[@]}"; do
        mode=$(stat -c %a "$source_root/$file")
        install -Dm"$mode" -- "$source_root/$file" "$initramfs/$file"
    done
fi

for file in "${files[@]}"; do
    cmp -- "$source_root/$file" "$initramfs/$file"
done
printf 'Verified %s early Plymouth files, including %s catalogs.\n' "${#files[@]}" "${#catalogs[@]}"
