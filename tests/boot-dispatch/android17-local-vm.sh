#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Development-only guest archive. Do not feed this to the release producer.
[[ ${BASH_SOURCE[0]} != "$0" && $PWD == /dev/shm/uke-init-vm.* && $PWD == "$work" ]] || exit 2

prepare_local_guest() {
    local item
    release=7.3.8-uke-local
    local prefix=lib/modules/$release
    bash "$repo/tools/boot/audit-android-kernel.sh" "$linux_source" "$development" both
    (cd "$development" && sha256sum --strict --quiet -c SHA256SUMS)
    for item in 'CONFIG_INITRAMFS_SOURCE=""' '# CONFIG_INITRAMFS_FORCE is not set' \
            CONFIG_BOOT_CONFIG_FORCE=y CONFIG_RD_GZIP=y CONFIG_MODULE_SIG_FORCE=y; do
        grep -Fxq "$item" "$development/config"
    done
    grep -q '^CONFIG_CMDLINE="rdinit=/usr/lib/systemd/systemd ' "$development/config"
    if (( ufs_test )); then
        for item in CONFIG_SCSI_UFSHCD_PCI=y CONFIG_BLK_DEV_SD=y CONFIG_PCI_HOST_GENERIC=y; do
            grep -Fxq "$item" "$development/config"
        done
    fi
    [[ $(< "$development/kernel.release") == "$release" ]]
    cp -- "$development/Image" guest
    check guest "$(awk '$2=="Image" {print $1}' "$development/SHA256SUMS")"
    sed -n 's/^\(kernel\/.*\.ko\)\.zst$/\1/p' "$android/uke-android17.modules" > selected
    [[ $(sort -u selected | wc -l) == 35 ]]
    openssl x509 -inform DER -in "$development/signing_key.x509" -out cert.pem
    verified_local_modules selected local
    mkdir -p "initrd/$prefix"
    mv "local/$prefix/kernel" "initrd/$prefix/"
    cp selected "initrd/$prefix/modules.load"
    cp "local/$prefix/modules.dep" "initrd/$prefix/"
    [[ $(wc -l < "initrd/$prefix/modules.dep") == 35 ]]
    printf 'file /first_stage_ramdisk/fstab.qcom early/first_stage_ramdisk/fstab.qcom 0644 0 0\n' > overlay
    find initrd -mindepth 1 -type d -printf 'dir /%P 0755 0 0\n' | sort >> overlay
    find initrd -type f -printf 'file /%P %p 0644 0 0\n' | sort >> overlay
    "$gen" -t 0 overlay | gzip -n -9 > local.gz
    check generic/first-stage.cpio.gz 26d1b5c4b01f4de28ab74ab843a1eeac0f33ac59d292648fd401df9594585fa6
    cat generic/first-stage.cpio.gz local.gz bootstrap.gz > ramdisk
    sha256sum guest launcher ramdisk > hashes
}

verified_local_modules() {
    local list=$1 root=$2 prefix=lib/modules/$release path module file
    local -a files=()
    while read -r module; do
        [[ $module =~ ^kernel/([a-zA-Z0-9_-]+/)*[a-zA-Z0-9_-]+\.ko$ ]]
        files+=("$prefix/$module")
    done < "$list"
    mkdir "$root"
    tar -C "$root" --zstd -xf "$development/modules.tar.zst" --no-same-owner --no-same-permissions -- "${files[@]}"
    for path in "${files[@]}"; do
        file=$root/$path
        [[ -f $file && ! -L $file && $(modinfo -F vermagic "$file") == "$release "* ]]
        perl "$linux_source/scripts/extract-module-sig.pl" -0 "$file" >body 2>extract.log
        perl "$linux_source/scripts/extract-module-sig.pl" -s "$file" >signature.der 2>>extract.log
        openssl cms -verify -binary -inform DER -in signature.der -content body \
            -certfile cert.pem -nointern -noverify -out /dev/null 2>verify.log
    done
    depmod -b "$root" "$release" 2>"$root.depmod.log"
}

local_display_modules() {
    local prefix=lib/modules/$release target=vendor_dlkm.fs/lib/modules/uke-display
    sed 's/\.zst$//' "$android/uke-android17-display.modules" > display.load
    [[ $(sort -u display.load | wc -l) == 21 && $(cat selected display.load | sort -u | wc -l) == 56 ]]
    verified_local_modules display.load display
    mkdir -p "$target"
    mv "display/$prefix/kernel" "$target/"
    cp display.load "$target/modules.load"
    cp "display/$prefix/modules.dep" "$target/"
    touch "$target"/modules.{alias,blocklist,options,softdep,preloaded}
    [[ $(wc -l < "$target/modules.dep") == 21 ]]
    find vendor_dlkm.fs -type d -exec chmod 0755 {} +
    find vendor_dlkm.fs -type f -exec chmod 0644 {} +
    echo 'vendor_file /' > vendor_dlkm.labels
    find vendor_dlkm.fs -mindepth 1 -printf 'vendor_file /%P\n' | sort >> vendor_dlkm.labels
}
