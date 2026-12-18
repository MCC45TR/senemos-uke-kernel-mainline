#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Local, single-use ARM64 RAM boot. Call from the PC kernel launcher.
# Pin the applied tree and the capture inputs from the same verified core.
# Never publish the image, the pair directory or any intermediate object.
set -Eeuo pipefail
umask 077
ulimit -c 0
export LC_ALL=C
[[ $EUID != 0 && $(uname -sm) == 'Linux x86_64' && $# == 19 ]] || {
    echo 'Usage: link-fedora-backup.sh TREE SHA256 CAPTURE_CONFIG SHA256 MODULE_CERT_DER SHA256 JOBS <stage-fedora-backup.sh arguments>' >&2
    exit 2
}
here=$(dirname "$(realpath -e -- "$0")")
tree=$(realpath -e -- "$1")
pin=$2
seed=$(realpath -e -- "$3")
cert=$(realpath -e -- "$5")
jobs=$7
device=$(realpath -e -- "${19}")
[[ $device == "${19}" && ${device##*/} == device && $(stat -fc %T "$device") == tmpfs &&
   $(stat -c '%u:%a' "$device") == "$EUID:700" && ! -e $device/backup.img && ! -L $device/backup.img ]]
[[ $pin =~ ^[a-f0-9]{64}$ && $4 =~ ^[a-f0-9]{64}$ && $6 =~ ^[a-f0-9]{64}$ &&
   $jobs =~ ^[1-9][0-9]?$ && $jobs -le 32 && $tree != / && ! -e $tree/.config &&
   ! -e $tree/include/config && -f $seed && -f $cert ]]
# tmpfs may otherwise have a persistent swap backing.
awk 'NR>1 && $1 !~ /^\/dev\/zram[0-9]+$/ {exit 1}' /proc/swaps
(( $(df -Pk "$device" | awk 'NR==2{print $4}') >= 6*1024*1024 ))
(( $(df -Pi "$device" | awk 'NR==2{print $4}') >= 150000 ))
awk '/^MemAvailable:/ {ok=$2>=10*1024*1024} END{exit !ok}' /proc/meminfo
[[ $(bash "$here/../hash-applied-linux-tree.sh" "$tree") == "$pin" ]]
work=$(mktemp -d "$device/.link.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
trap 'exit 130' INT TERM HUP
export TMPDIR=$work CCACHE_DISABLE=1
unset KBUILD_OUTPUT KBUILD_EXTMOD KBUILD_EXTMOD_OUTPUT KCONFIG_CONFIG MAKEFLAGS MFLAGS KERNELRELEASE \
    INSTALL_MOD_PATH INSTALL_PATH CROSS_COMPILE CC CXX CFLAGS LDFLAGS KCFLAGS KCPPFLAGS
build=$work/build
mkdir "$build"
cp "$seed" "$work/capture.config"
cp "$cert" "$work/module.x509"
printf '%s  %s\n' "$4" "$work/capture.config" "$6" "$work/module.x509" >"$work/inputs"
sha256sum -c --strict --quiet "$work/inputs"
shift 7
[[ $2 =~ ^[a-f0-9]{64}$ && -f $1 && ! -L $1 ]]
printf '%s  %s\n' "$2" "$1" |sha256sum -c --strict --quiet -
config=$build/.config
cp "$work/capture.config" "$config"
for flag in ARM64 ARCH_QCOM RUST BLK_DEV_INITRD RD_GZIP INITRAMFS_FORCE CMDLINE_FORCE IKCONFIG \
            MODULES MODULE_SIG_FORCE MODULE_SIG_ALL SYSTEM_TRUSTED_KEYRING; do
    grep -Fxq "CONFIG_$flag=y" "$config"
done
grep -Fxq 'CONFIG_MODULE_SIG_KEY="certs/signing_key.pem"' "$config"
args=$(sed -n 's/^CONFIG_CMDLINE="\([^"]*\)"$/\1/p' "$config")
old='senemos.boot=provision-v1 rd.systemd.unit=uke-provision-capture.target'
[[ $args == 'rdinit=/usr/lib/systemd/systemd root=PARTLABEL=linux '*" $old" ]]
args=${args%" $old"}
[[ $args != *senemos.boot=* && $args != *systemd.unit=* && $args != *senemos.debug=* && $args != *$'\n'* ]]
# Use the public certificate to link Image only. No module signing key is needed.
openssl x509 -inform DER -in "$work/module.x509" -out "$build/module.crt"
openssl x509 -in "$build/module.crt" -outform DER | cmp - "$work/module.x509"
gzip -dc "$1" |cpio -it --quiet >"$work/members"
release=$(sed -nE 's@^usr/lib/modules/([0-9]+\.[0-9]+\.[0-9]+-[1-9][0-9]*-unstable)/.*@\1@p' "$work/members" |sort -u)
[[ $release =~ ^[0-9]+\.[0-9]+\.[0-9]+-[1-9][0-9]*-unstable$ ]]
# Two local builds can share a release string but have different signing keys.
# Check every capture module against the certificate before adding the pair.
grep -E '\.ko(\.|$)' "$work/members" >"$work/modules"
mkdir "$work/check"
(
    cd "$work/check"
    prefix=usr/lib/modules/$release/kernel
    while read -r path; do
        [[ $path == "$prefix/"* && ${path#"$prefix/"} =~ ^([a-zA-Z0-9_-]+/)*[a-zA-Z0-9_-]+\.ko\.zst$ ]]
    done <"$work/modules"
    gzip -dc |cpio -idm --quiet --no-absolute-filenames --no-preserve-owner '*.ko.zst'
    find usr -type f |sort |cmp - <(sort "$work/modules")
    while read -r path; do
        zstd -qdc "$path" >check.ko
        [[ $(modinfo -F vermagic ./check.ko) == "$release "* ]]
        perl "$tree/scripts/extract-module-sig.pl" -0 check.ko >body 2>extract.log
        perl "$tree/scripts/extract-module-sig.pl" -s check.ko >signature.der 2>>extract.log
        if ! openssl cms -verify -binary -inform DER -in signature.der -content body \
            -certfile "$build/module.crt" -nointern -noverify -out /dev/null 2>verify.log; then
            echo "Capture module does not match the pinned certificate: $path" >&2
            exit 1
        fi
    done <"$work/modules"
) <"$1"
printf 'Verified %s signed %s capture modules\n' "$(wc -l <"$work/modules")" "$release"
flags=$(env -u LD_LIBRARY_PATH bash "$here/stage-fedora-backup.sh" "$@")
[[ $flags == 'senemos.boot=fedora-backup-v1 rd.systemd.unit=uke-fedora-backup.target' ]]
archive=$build/backup.cpio.gz
cat "$1" "$device/backup-private.cpio.gz" >"$archive"
gzip -t "$archive"
printf '%s  %s\n' "$2" "$1" |sha256sum -c --strict --quiet -
sha256sum "$archive" >>"$work/inputs"
bash "$tree/scripts/config" --file "$config" --set-str CMDLINE "$args $flags" \
    --set-str INITRAMFS_SOURCE backup.cpio.gz --set-str MODULE_SIG_KEY module.crt
cp "$config" "$work/expected.config"
export ARCH=arm64 LLVM=1 LLVM_IAS=1 KRUSTFLAGS=-Dwarnings HOSTRUSTFLAGS=-Dwarnings
make_args=(-s --no-print-directory -C "$tree" O="$build" LOCALVERSION="-${release#*-}" -j"$jobs")
make "${make_args[@]}" olddefconfig
cmp "$work/expected.config" "$config"
[[ $(make "${make_args[@]}" kernelrelease) == "$release" ]]
make "${make_args[@]}" rustavailable
make "${make_args[@]}" Image
built=$build/arch/arm64/boot/Image
[[ ! -e $build/certs/signing_key.pem && $(<"$build/include/config/kernel.release") == "$release" ]]
sha256sum -c --strict --quiet "$work/inputs"
cmp "$work/module.x509" "$build/certs/signing_key.x509"
cmp "$work/expected.config" "$config"
bash "$tree/scripts/extract-ikconfig" "$built" |cmp - "$config"
image_size=$(stat -c '%s' -- "$built")
((image_size >= 64 && 4096 + (image_size + 4095) / 4096 * 4096 <= 100663296))
[[ $(od --endian=little -An -tx4 -j56 -N4 -- "$built" | tr -d '[:space:]') == 644d5241 ]]

symbol_address() {
    awk -v name="$1" '$3 == name { print $1; found++ } END { exit found != 1 }' "$link_map"
}
link_map=$build/System.map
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
verify_embedded "$work/module.x509" system_certificate_list module_cert_size
verify_embedded "$archive" __initramfs_start __initramfs_size
[[ $(bash "$here/../hash-applied-linux-tree.sh" "$tree") == "$pin" ]]
g++ -std=c++20 -O2 -Wall -Wextra -Werror "$here/../boot-image.cpp" -o "$work/codec"
"$work/codec" create-bootloader-compat "$built" "$work/backup.img"
"$work/codec" extract "$work/backup.img" "$work/readback"
cmp "$built" "$work/readback"
[[ $(stat -c '%s' "$work/backup.img") == 100663296 ]]
chmod 0600 "$work/backup.img"
ln -T -- "$work/backup.img" "$device/backup.img"
printf 'Verified RAM-only %s backup boot image (%s kernel bytes)\n' "$release" "$image_size"
