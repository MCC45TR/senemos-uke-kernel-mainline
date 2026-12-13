#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
umask 022

[[ $# == 5 && $4 =~ ^[1-9][0-9]*$ && ${GBOS_RAM_PROBE:-0} =~ ^[01]$ ]]
tree=$(realpath -e -- "$1")
baseline=$(realpath -e -- "$2")
artifact=$(realpath -m -- "$3")
jobs=$4
profile=$(realpath -e -- "$5")
mkdir -- "$artifact"
build=$(mktemp -d "${artifact%/*}/gbos-kbuild.XXXXXXXX")
out=$build/kernel
stage=$build/modules
source_paths=$build/profile-source-paths
bash "$profile/tools/build/prepare-googlebookos-source.sh" files "$tree" > "$source_paths"
[[ -s $source_paths ]]
saved=$build/source-before
mkdir "$saved"
while IFS= read -r file; do
    [[ $file =~ ^(arch|block|drivers|fs|include)/[a-zA-Z0-9_./-]+$ && $file != *..* ]]
    if [[ -f $tree/$file && ! -L $tree/$file ]]; then
        (cd "$tree"; cp -p --parents -- "$file" "$saved")
    else
        [[ ! -e $tree/$file && ! -L $tree/$file ]]
    fi
done < "$source_paths"

restore_sources() {
    local status=$? file
    trap - EXIT
    while IFS= read -r file; do
        if [[ -f $saved/$file ]]; then
            if ! cmp -s "$saved/$file" "$tree/$file"; then
                cp -p -- "$saved/$file" "$tree/$file" || status=1
                cmp -s "$saved/$file" "$tree/$file" || status=1
            fi
        else
            rm -f -- "$tree/$file" || status=1
        fi
    done < "$source_paths"
    exit "$status"
}
trap restore_sources EXIT

make -C "$profile" googlebookos-prepare KERNEL_SRC="$tree"
make -C "$profile" googlebookos-config KERNEL_SRC="$tree" FEDORA_CONFIG="$baseline" KERNEL_OUT="$out"
make -C "$profile" -j"$jobs" googlebookos-build KERNEL_SRC="$tree" FEDORA_CONFIG="$baseline" KERNEL_OUT="$out"
release=$(<"$out/include/config/kernel.release")
[[ $release =~ ^[0-9]+\.[0-9]+\.[0-9]+-googlebookos$ ]]
grep -aqF "Linux version $release " "$out/arch/arm64/boot/Image"
readelf -h "$out/vmlinux" | grep -E 'Machine:.*AArch64'
dtb=$out/arch/arm64/boot/dts/qcom/sm7675-xiaomi-uke.dtb
fdtget "$dtb" / compatible | tr ' ' '\n' | grep -Fx 'xiaomi,uke'

make -C "$tree" -j"$jobs" O="$out" ARCH=arm64 LLVM=1 LOCALVERSION= \
    INSTALL_MOD_PATH="$stage" INSTALL_MOD_STRIP=1 DEPMOD=true modules_install
module_dir=$stage/lib/modules/$release
find "$module_dir" -maxdepth 1 -type l \( -name build -o -name source \) -delete
depmod -b "$stage" "$release"
[[ -s $module_dir/modules.dep && -s $out/Module.symvers ]]
sample=$(find "$module_dir/kernel" -type f \( -name '*.ko' -o -name '*.ko.zst' -o -name '*.ko.xz' -o -name '*.ko.gz' \) -print -quit)
[[ -n $sample ]]
bash "$profile/tools/build/check-googlebookos-module.sh" "$out" "$sample"

install -m644 "$out/arch/arm64/boot/Image" "$dtb" "$out/Module.symvers" "$out/System.map" "$artifact/"
install -m644 "$out/.config" "$artifact/config"
install -m644 "$out/certs/signing_key.x509" "$artifact/module-signing.x509"
printf '%s\n' "$release" > "$artifact/kernel.release"
"$tree/scripts/diffconfig" "$baseline" "$out/.config" > "$artifact/config-delta.txt"
tar --sort=name -C "$stage" -cf - lib/modules | zstd -q -T2 -o "$artifact/modules.tar.zst"
(cd "$artifact"; sha256sum Image sm7675-xiaomi-uke.dtb Module.symvers System.map config \
    module-signing.x509 kernel.release config-delta.txt modules.tar.zst > SHA256SUMS)

if [[ ${GBOS_RAM_PROBE:-0} == 1 ]]; then
    probe=$artifact/ram-probe
    bash "$profile/boot/image/stage-googlebookos-ram-probe.sh" "$artifact" /usr/bin/busybox "$probe" \
        "$tree/native-generated/emergency-adsp/dracut/emergency-adsp.sha256"
    archive=$probe/probe-ramdisk.cpio.gz
    cmdline='console=tty0 console=ttyAMA0 fbcon=nodefer fbcon=map:0 fbcon=font:TER16x32 consoleblank=0 loglevel=4 rdinit=/gbos/init root=/dev/ram0 rootfstype=ramfs ro panic=15 efi=noruntime regulator_ignore_unused clk_ignore_unused pd_ignore_unused'
    bash "$tree/scripts/config" --file "$out/.config" \
        --set-str INITRAMFS_SOURCE "$archive" --enable INITRAMFS_FORCE \
        --set-str CMDLINE "$cmdline" --enable CMDLINE_FORCE \
        --disable QCOM_UKE_FEDORA_ROOT_SELECTOR --disable BOOT_CONFIG
    make -C "$tree" O="$out" ARCH=arm64 LLVM=1 LOCALVERSION= olddefconfig
    for setting in CONFIG_INITRAMFS_FORCE=y CONFIG_CMDLINE_FORCE=y \
        "CONFIG_CMDLINE=\"$cmdline\"" "CONFIG_INITRAMFS_SOURCE=\"$archive\"" \
        '# CONFIG_QCOM_UKE_FEDORA_ROOT_SELECTOR is not set' '# CONFIG_BOOT_CONFIG is not set'; do
        grep -Fxq "$setting" "$out/.config"
    done
    make -C "$tree" -j"$jobs" O="$out" ARCH=arm64 LLVM=1 LOCALVERSION= Image modules
    [[ $(<"$out/include/config/kernel.release") == "$release" ]]
    cmp "$artifact/Module.symvers" "$out/Module.symvers"
    cmp "$artifact/module-signing.x509" "$out/certs/signing_key.x509"
    base=$(awk '$3 == "_text" {print $1}' "$out/System.map")
    initramfs=$(awk '$3 == "__initramfs_start" {print $1}' "$out/System.map")
    [[ $base =~ ^[a-f0-9]{16}$ && $initramfs =~ ^[a-f0-9]{16}$ ]]
    offset=$((16#$initramfs - 16#$base))
    (( offset > 0 ))
    image=$out/arch/arm64/boot/Image
    cmp --ignore-initial="$offset:0" --bytes="$(stat -c '%s' "$archive")" "$image" "$archive"
    install -m644 "$image" "$probe/Image"
    install -m644 "$out/.config" "$probe/config"
    chmod 0755 "$probe"
    chmod 0644 "$archive" "$probe/modules.load"
    rpm -qf --qf '%{NAME}-%{VERSION}-%{RELEASE}.%{ARCH}\n%{SOURCERPM}\n' /usr/bin/busybox > "$probe/busybox.rpm"
    (cd "$artifact"; sha256sum ram-probe/{Image,config,probe-ramdisk.cpio.gz,modules.load,busybox.rpm} >> SHA256SUMS)
    printf 'Verified the embedded RAM probe, kernel and signed module ABI.\n'
fi
rm -- "$out/certs/signing_key.pem"
printf 'GooglebookOS kernel export verified for %s.\n' "$release"
exit 42
