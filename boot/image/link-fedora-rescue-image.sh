#!/usr/bin/bash
# SPDX-License-Identifier: MIT
# Relink a prepared ARM64 kernel with the enrolled standalone Fedora rescue initramfs.
set -Eeuo pipefail
export LC_ALL=C
umask 077

usb_console=false
if [[ ${!#} == --fedora-usb-rescue ]]; then
    usb_console=true
    set -- "${@:1:$#-1}"
fi
[[ $# == 6 || ( $# == 9 && $7 == --signed-module-certificate ) ||
    ( $# == 11 && $7 == --signed-module-certificate && ${10} == --system-map ) ]] || {
    echo "Usage: ${0##*/} PREPARED_LINUX_TREE DEDICATED_BUILD_OUTPUT CPIO_GZIP CPIO_SHA256 JOBS NEW_IMAGE [--signed-module-certificate CERTIFICATE_DER CERTIFICATE_SHA256 [--system-map NEW_SYSTEM_MAP]] [--fedora-usb-rescue]" >&2
    exit 2
}
[[ $(uname -m) == aarch64 && -f $3 && ! -L $3 &&
   $4 =~ ^[0-9a-f]{64}$ && $5 =~ ^[1-9][0-9]*$ && ! -e $6 && ! -L $6 ]]
tree=$(realpath -e -- "$1")
build=$(realpath -e -- "$2")
source_cpio=$(realpath -e -- "$3")
digest=$4
jobs=$5
output_dir=$(realpath -e -- "$(dirname -- "$6")")
output=$output_dir/$(basename -- "$6")
map_output=''
if [[ $# == 11 ]]; then
    map_output=$(realpath -m -- "${11}")
    [[ ! -e ${11} && ! -L ${11} && ${map_output%/*} == "$output_dir" && $map_output != "$output" ]]
fi
config=$build/.config
built=$build/arch/arm64/boot/Image
certificate=$build/certs/signing_key.x509
signing_key=$build/certs/signing_key.pem
[[ -d $tree && -d $build && -d $output_dir && $tree != "$build" && $output != "$built" &&
   -f $tree/Makefile && -f $tree/scripts/config && -f $tree/scripts/extract-ikconfig &&
   -f $config && ! -L $config &&
   ! -e $built && ! -L $built ]]
if [[ $# -ge 9 ]]; then
    [[ -f $8 && ! -L $8 && $9 =~ ^[a-f0-9]{64}$ && ! -e $signing_key && ! -L $signing_key ]]
    incoming_certificate=$(realpath -e -- "$8")
    [[ $incoming_certificate != "$certificate" ]]
else
    [[ -f $certificate && ! -L $certificate && -f $signing_key && ! -L $signing_key ]]
fi

# The dedicated O= directory may contain prepared objects and signing inputs,
# but must never be the output containing the normal kernel's Image.
exec {build_lock}< "$build"
flock -n "$build_lock"
[[ ! -e $built && ! -L $built && ! -e $output && ! -L $output ]]
release=$(<"$build/include/config/kernel.release")
[[ $release =~ ^[0-9]+\.[0-9]+\.[0-9]+-[1-9][0-9]*-unstable$ ]]

require_config() {
    local flag
    for flag in BLK_DEV_INITRD RD_GZIP INITRAMFS_FORCE CMDLINE_FORCE MODULE_SIG_FORCE SYSTEM_TRUSTED_KEYRING; do
        grep -Fxq "CONFIG_${flag}=y" "$1"
    done
}
require_config "$config"
grep -Fxq 'CONFIG_MODULE_SIG_KEY="certs/signing_key.pem"' "$config"

receipt_name=.fedora-rescue-link
receipt=$build/$receipt_name
mkdir -- "$receipt"
publication=''
cleanup() {
    local status=$?
    trap - EXIT
    if ((status)) && [[ -n $map_output && -n $publication && $map_output -ef $publication/System.map ]]; then
        unlink -- "$map_output" || status=44
    fi
    if [[ -e $built || -L $built ]]; then unlink -- "$built" || status=44; fi
    if [[ -n $publication ]]; then find "$publication" -depth -delete || status=44; fi
    find "$receipt" -depth -delete || status=44
    exit "$status"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

ramdisk_input=$receipt_name/rescue.cpio.gz
ramdisk=$build/$ramdisk_input
link_config=$receipt/rescue.config
cp --reflink=auto -- "$source_cpio" "$ramdisk"
printf '%s  %s\n' "$digest" "$ramdisk" > "$receipt/ramdisk.sha256"
sha256sum -c --strict --quiet "$receipt/ramdisk.sha256"
gzip -t -- "$ramdisk"
cp -- "$config" "$link_config"

expected_certificate=$receipt/module-signing.x509
filter='^CONFIG_(CMDLINE|INITRAMFS_SOURCE)='
if [[ $# -ge 9 ]]; then
    cp -- "$incoming_certificate" "$expected_certificate"
    printf '%s  %s\n' "$9" "$expected_certificate" | sha256sum -c --strict --quiet
    # The Image target only extracts the certificate. Kbuild generates a key at the default path.
    public_pem_input=$receipt_name/module-signing.crt
    public_pem=$build/$public_pem_input
    openssl x509 -inform DER -in "$expected_certificate" -out "$public_pem"
    openssl x509 -in "$public_pem" -outform DER | cmp - "$expected_certificate"
    [[ ! -L $certificate && ! -L $signing_key && ! -e $signing_key ]]
    if [[ -e $certificate ]]; then cmp -- "$expected_certificate" "$certificate"; fi
    sha256sum -- "$config" "$expected_certificate" "$public_pem" > "$receipt/link-inputs.sha256"
    bash "$tree/scripts/config" --file "$link_config" --set-str MODULE_SIG_KEY "$public_pem_input"
    filter='^CONFIG_(CMDLINE|INITRAMFS_SOURCE|MODULE_SIG_KEY)='
else
    cert_spki=$(openssl x509 -inform DER -in "$certificate" -pubkey -noout |
        openssl pkey -pubin -outform DER | sha256sum)
    key_spki=$(openssl pkey -in "$signing_key" -pubout -outform DER | sha256sum)
    [[ $cert_spki == "$key_spki" ]]
    cp -- "$certificate" "$expected_certificate"
    sha256sum -- "$config" "$certificate" "$signing_key" "$expected_certificate" > "$receipt/link-inputs.sha256"
fi

original_cmdline=$(sed -n 's/^CONFIG_CMDLINE="\([^"]*\)"$/\1/p' "$config")
[[ -n $original_cmdline && $original_cmdline != *$'\n'* ]]
read -r -a options <<< "$original_cmdline"
cmdline=(rdinit=/init)
for option in "${options[@]}"; do
    case "$option" in
        console=*|fbcon=*|consoleblank=*|quiet|loglevel=*|rd.systemd.show_status=*|systemd.show_status=*|panic=*|\
        regulator_ignore_unused|clk_ignore_unused|pd_ignore_unused|msm.separate_gpu_kms=*|pm_debug_messages)
            cmdline+=("$option");;
    esac
done
[[ " ${cmdline[*]} " == *' console=tty0 '* && " ${cmdline[*]} " == *' console=ttyAMA0 '* ]]
if [[ $usb_console == true && " ${cmdline[*]} " != *' fbcon=nodefer '* ]]; then
    cmdline+=(fbcon=nodefer)
fi

bash "$tree/scripts/config" --file "$link_config" --set-str CMDLINE "${cmdline[*]}"
bash "$tree/scripts/config" --file "$link_config" --set-str INITRAMFS_SOURCE "$ramdisk_input"
release_flags=(ARCH=arm64 LLVM=1 LOCALVERSION="-${release#*-}" KCONFIG_CONFIG="$link_config")
make -C "$tree" O="$build" "${release_flags[@]}" olddefconfig
cmp <(grep -Ev "$filter" "$config") <(grep -Ev "$filter" "$link_config")
require_config "$link_config"
if [[ $# -ge 9 ]]; then
    grep -Fxq "CONFIG_MODULE_SIG_KEY=\"$public_pem_input\"" "$link_config"
fi
grep -Fxq "CONFIG_CMDLINE=\"${cmdline[*]}\"" "$link_config"
grep -Fxq "CONFIG_INITRAMFS_SOURCE=\"$ramdisk_input\"" "$link_config"
[[ $(make -s -C "$tree" O="$build" "${release_flags[@]}" kernelrelease) == "$release" ]]

make -C "$tree" O="$build" "${release_flags[@]}" -j"$jobs" Image
sha256sum -c --strict --quiet "$receipt/link-inputs.sha256" "$receipt/ramdisk.sha256"
cmp -- "$expected_certificate" "$certificate"
if [[ $# -ge 9 ]]; then
    [[ ! -e $signing_key && ! -L $signing_key ]]
fi
[[ $(<"$build/include/config/kernel.release") == "$release" && -f $built && ! -L $built ]]
image_size=$(stat -c '%s' -- "$built")
((image_size >= 64 && 4096 + (image_size + 4095) / 4096 * 4096 <= 100663296))
[[ $(od --endian=little -An -tx4 -j56 -N4 -- "$built" | tr -d '[:space:]') == 644d5241 ]]
bash "$tree/scripts/extract-ikconfig" "$built" > "$receipt/embedded.config"
cmp -- "$link_config" "$receipt/embedded.config"

symbol_address() {
    awk -v name="$1" '$3 == name { print $1; found++ } END { exit found != 1 }' "$link_map"
}
link_map=$receipt/System.map
install -m0444 -- "$build/System.map" "$link_map"
image_start=$(symbol_address _text)
[[ $image_start =~ ^[a-fA-F0-9]{16}$ ]]
symbol_offset() {
    local address offset
    address=$(symbol_address "$1")
    [[ $address =~ ^[a-fA-F0-9]{16}$ ]]
    offset=$((16#$address - 16#$image_start))
    ((offset >= 0 && offset < image_size))
    printf '%s\n' "$offset"
}
verify_embedded() {
    local file=$1 offset size_offset size linked_size
    offset=$(symbol_offset "$2")
    size_offset=$(symbol_offset "$3")
    size=$(stat -c '%s' -- "$file")
    ((offset + size <= image_size && size_offset + 8 <= image_size))
    read -r linked_size < <(od --endian=little -An -tu8 -j "$size_offset" -N8 -- "$built")
    [[ $linked_size == "$size" ]]
    cmp -n "$size" -i "$offset:0" -- "$built" "$file"
}
verify_embedded "$expected_certificate" system_certificate_list module_cert_size
verify_embedded "$ramdisk" __initramfs_start __initramfs_size

publication=$(mktemp -d -- "$output_dir/.fedora-rescue-image.XXXXXXXX")
cp --reflink=auto -- "$built" "$publication/Image"
cmp -- "$built" "$publication/Image"
if [[ -n $map_output ]]; then
    install -m0444 -- "$link_map" "$publication/System.map"
    ln -T -- "$publication/System.map" "$map_output"
fi
ln -T -- "$publication/Image" "$output"
