#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Link the dedicated PC provisioning profiles from the already built kernel.
set -Eeuo pipefail
export LC_ALL=C ARCH=arm64 LLVM=1
umask 077
[[ $# == 5 && $(uname -m) == aarch64 && $4 =~ ^[0-9]+[.][0-9]+[.][0-9]+-[1-9][0-9]*-unstable$ &&
   $5 =~ ^[1-9][0-9]*$ && ${SOURCE_DATE_EPOCH:-} =~ ^[0-9]+$ ]]
kernel=$(realpath -e -- "$1") out=$(realpath -e -- "$2") base=$(realpath -e -- "$3")
release=$4 jobs=$5
here=$(cd -- "$(dirname -- "$0")" && pwd)
boot=$here/..
config=$out/.config
selector=$kernel/arch/arm64/kernel/uke-root-selector.h
image=$out/arch/arm64/boot/Image
result=$out/provisioning-images
[[ -f $selector && ! -L $selector && -s $image && -x $out/usr/gen_init_cpio &&
   $(<"$out/include/config/kernel.release") == "$release" &&
   $(<"$kernel/native-generated/usb-profile") == typec-v1 &&
   ! -e $result && ! -L $result && ! -e $base/etc/uke-shared-boot.profile ]]
# Two provisioning copies, transient kernel links and their packer readbacks.
(( $(df -Pk -- "$out" | awk 'NR==2 {print $4}') >= 2 * 1024 * 1024 ))
grep -Fxq 'CONFIG_INITRAMFS_FORCE=y' "$config"
grep -Fxq 'CONFIG_CMDLINE_FORCE=y' "$config"
grep -Fxq 'CONFIG_BLK_DEV_LOOP=y' "$config"
grep -Fxq 'CONFIG_F2FS_STAT_FS=y' "$config"
cmdline=$(sed -n 's/^CONFIG_CMDLINE="\([^"]*\)"$/\1/p' "$config")
[[ $cmdline == 'rdinit=/usr/lib/systemd/systemd root=PARTLABEL=linux '*" senemos.boot=shared-v1" ]]
cmdline=${cmdline%" senemos.boot=shared-v1"}
[[ $cmdline != *senemos.boot=* && $cmdline != *rd.systemd.unit=* ]]

work=$(mktemp -d "$out/.provisioning-images.XXXXXXXX")
cp -p -- "$config" "$work/saved.config"
cp -p -- "$selector" "$work/saved-selector.h"
restore() {
    local status=$?
    trap - EXIT
    if cp -p -- "$work/saved.config" "$config" && cp -p -- "$work/saved-selector.h" "$selector"; then
        # The final shared link must rebuild the selector and the initramfs.
        rm -f -- "$out/arch/arm64/kernel/uke-abl.o"
        find "$work" -depth -delete
    else
        printf 'The original kernel build inputs are retained at %s\n' "$work" >&2
        status=44
    fi
    exit "$status"
}
trap restore EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

if ! cmp -s -- "$selector" "$boot/uke-root-selector.h"; then
    printf '%s  %s\n' c9d89868ba59eb70d042bbb3f70f8c036a3b45004e9f82c2a2accd1bb7cde94d "$selector" |
        sha256sum -c --strict --quiet -
    install -m644 -- "$boot/uke-root-selector.h" "$selector"
fi
for role in capture write; do
    clang++ -std=c++17 -O2 -Wall -Wextra -Werror -ffile-prefix-map="$PWD"=. \
        "$here/gpt-$role.cpp" -o "$work/uke-gpt-$role" -lcrypto -lz
done
clang++ -std=c++17 -O2 -Wall -Wextra -Werror "$here/../../../tests/boot/provision-gpt.cpp" \
    -o "$work/provision-gpt-test" -lcrypto -lz
mkdir "$work/test" "$work/result"
"$work/provision-gpt-test" "$work/test"
clang++ -std=c++20 -O2 -Wall -Wextra -Werror "$boot/boot-image.cpp" -o "$work/boot-image"

for profile in capture write; do
    init=$work/$profile-initramfs
    cp -a --reflink=auto -- "$base" "$init"
    inputs=("$work/uke-gpt-capture")
    if [[ $profile == write ]]; then inputs+=("$work/uke-gpt-write"); fi
    staged=$(bash "$here/stage-capture.sh" "$init" "${inputs[@]}")
    flags=${staged##*$'\n'}
    archive=$work/$profile.cpio.gz
    bash "$boot/../audit/check-target-payload.sh" "$init"
    bash "$boot/../audit/check-target-privacy.sh" "$init"
    find "$init" -exec touch -h -d "@$SOURCE_DATE_EPOCH" {} +
    bash "$boot/make-initramfs-cpio.sh" "$init" "$out/usr/gen_init_cpio" "$archive" "$SOURCE_DATE_EPOCH"

    cp -- "$work/saved.config" "$config"
    bash "$kernel/scripts/config" --file "$config" --set-str CMDLINE "$cmdline $flags" --set-str INITRAMFS_SOURCE "$archive"
    release_args=(LOCALVERSION="-${release#*-}")
    make -C "$kernel" O="$out" "${release_args[@]}" olddefconfig
    [[ $(make -s -C "$kernel" O="$out" "${release_args[@]}" kernelrelease) == "$release" ]]
    grep -Fxq "CONFIG_CMDLINE=\"$cmdline $flags\"" "$config"
    grep -Fxq "CONFIG_INITRAMFS_SOURCE=\"$archive\"" "$config"
    make -C "$kernel" O="$out" "${release_args[@]}" -j"$jobs" Image
    target=$work/result/provision-$profile.img
    readback=$work/$profile-readback.Image
    "$work/boot-image" create-bootloader-compat "$image" "$target"
    "$work/boot-image" extract "$target" "$readback"
    cmp -- "$image" "$readback"
    bash "$kernel/scripts/extract-ikconfig" "$readback" | cmp - "$config"
    unlink "$readback"
    jq -n --arg profile "$profile" --arg release "$release" --arg cmdline "$flags" \
        --arg sha256 "$(sha256sum < "$target" | cut -d ' ' -f 1)" \
        --arg initramfs_sha256 "$(sha256sum < "$archive" | cut -d ' ' -f 1)" \
        --argjson bytes "$(stat -c %s "$target")" '
        {schema_version:1,$profile,$release,$cmdline,$sha256,$initramfs_sha256,$bytes}
    ' > "$work/result/provision-$profile.json"
done
(cd "$work/result"; sha256sum provision-{capture,write}.{img,json} > SHA256SUMS)
mv -T --no-clobber -- "$work/result" "$result"
[[ ! -e $work/result ]]
