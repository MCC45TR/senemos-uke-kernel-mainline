#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail
export LC_ALL=C

[[ $# == 5 ]] || {
    echo "Usage: ${0##*/} GEN_INIT_CPIO DISPATCHER FIXTURE_INIT KERNEL_RELEASE NEW_OUTPUT_DIRECTORY" >&2
    exit 2
}
repo=$(cd -- "$(dirname -- "$0")/../.." && pwd)
generator=$(realpath -e -- "$1")
dispatcher=$(realpath -e -- "$2")
init=$(realpath -e -- "$3")
release=$4
work=$(realpath -m -- "$5")
mkdir -m 700 -- "$work"
cd -- "$work"
ln -s -- "$init" fixture-init
printf 'linux\n' > linux-target
printf 'android\n' > android-target

android_archive() {
    "$generator" -t 0 "$1" > android.raw
    # mkbootfs uses a single link for the leading device directory.
    printf '00000001' | dd of=android.raw bs=1 seek=38 conv=notrunc status=none
    gzip -n < android.raw > "$2"
}

for target in linux android; do
    {
        if [[ $target == android ]]; then
            cat <<'EOF'
dir /dev 0755 0 0
nod /dev/null 0755 0 0 c 1 3
nod /dev/console 0755 0 0 c 5 1
nod /dev/urandom 0755 0 0 c 1 9
nod /dev/kmsg 0755 0 0 c 1 11
dir /dev 0755 0 0
EOF
        fi
        echo 'dir /proc 0755 0 0'
        if [[ $target == linux ]]; then
            echo 'dir /etc 0755 0 0'
            echo 'dir /etc/cmdline.d 0755 0 0'
            echo 'file /real-init fixture-init 0755 0 0'
            echo 'slink /init real-init 0777 0 0'
        else
            echo 'file /init fixture-init 0755 0 0'
        fi
        printf 'file /target %s-target 0640 1234 1235 /target-alias\n' "$target"
    } > "$target.list"
    if [[ $target == android ]]; then
        android_archive "$target.list" "$target.cpio.gz"
    else
        "$generator" -t 0 "$target.list" | gzip -n > "$target.cpio.gz"
    fi
done

bash "$repo/boot/initramfs/build-unified-initramfs.sh" "$generator" "$dispatcher" \
    linux.cpio.gz android.cpio.gz "$release" fixture 0 composed
image=$work/composed/unified-initramfs.cpio.gz
sha256sum "$image" > image.sha256

sed 's|^nod /dev/kmsg .*|nod /dev/kmsg 0755 0 0 c 1 1|' android.list > bad-android-prelude.list
android_archive bad-android-prelude.list bad-android-prelude.cpio.gz
sha=$(sha256sum < bad-android-prelude.cpio.gz)
compressed=$(stat -c %s bad-android-prelude.cpio.gz)
uncompressed=$(gzip -dc bad-android-prelude.cpio.gz | wc -c)
sed -E "s/^android .*/android fixture $compressed $uncompressed ${sha%% *}/" \
    composed/manifest > bad-android-prelude.manifest
if "$dispatcher" --verify bad-android-prelude.manifest linux.cpio.gz bad-android-prelude.cpio.gz \
    > bad-android-prelude.log 2>&1; then
    echo 'Accepted a changed Android device prelude' >&2
    exit 1
fi
grep -Fq 'unexpected Android device prelude' bad-android-prelude.log

reject() {
    local name=$1 message=$2 manifest=$3 linux=$4
    if "$dispatcher" --verify "$manifest" "$linux" android.cpio.gz > "$name.log" 2>&1; then
        printf 'Accepted invalid input %s\n' "$name" >&2
        return 1
    fi
    grep -Fq -- "$message" "$name.log"
}

printf '\n' | cat composed/manifest - > extra-manifest
reject repeated-manifest 'extra payload manifest data' extra-manifest linux.cpio.gz
printf '%513s' x > oversized-manifest
reject oversized-manifest 'invalid payload manifest size' oversized-manifest linux.cpio.gz
sed '1s/1$/2/' composed/manifest > bad-schema
reject invalid-schema 'unsupported payload manifest version' bad-schema linux.cpio.gz
sed -E '/^linux /s/[0-9a-f]{64}$/0000000000000000000000000000000000000000000000000000000000000000/' \
    composed/manifest > bad-digest
reject invalid-digest 'payload SHA-256 mismatch' bad-digest linux.cpio.gz
sed -E '/^linux /s/(linux linux [0-9]+) [0-9]+ /\1 134217729 /' composed/manifest > bad-limit
reject invalid-size 'payload exceeds archive size limits' bad-limit linux.cpio.gz
cp --reflink=auto -- "$init" wrong-abi-init
printf '\0\0' | dd of=wrong-abi-init bs=1 seek=18 conv=notrunc status=none
for violation in traversal symlink duplicate special dangling-init wrong-abi; do
    cp linux.list invalid.list
    case $violation in
        traversal) echo 'file ../outside linux-target 0600 0 0' >> invalid.list
                   message='invalid or reserved newc pathname' ;;
        symlink) echo 'slink /outside ../../outside 0777 0 0' >> invalid.list
                 message='invalid newc symlink' ;;
        duplicate) echo 'file /target linux-target 0600 0 0' >> invalid.list
                   message='duplicate newc pathname' ;;
        special) echo 'nod /unexpected 0600 0 0 b 8 0' >> invalid.list
                 message='unsupported newc entry type' ;;
        dangling-init) echo 'slink /init missing-init 0777 0 0' > invalid.list
                       message='payload init symlink does not name an archived entry' ;;
        wrong-abi) echo 'file /init wrong-abi-init 0755 0 0' > invalid.list
                   message='payload init does not match the expected ELF ABI' ;;
    esac
    "$generator" -t 0 invalid.list | gzip -n > invalid.cpio.gz
    sha=$(sha256sum < invalid.cpio.gz)
    compressed=$(stat -c %s invalid.cpio.gz)
    uncompressed=$(gzip -dc invalid.cpio.gz | wc -c)
    sed -E "s/^linux .*/linux linux $compressed $uncompressed ${sha%% *}/" \
        composed/manifest > invalid.manifest
    reject "$violation" "$message" invalid.manifest invalid.cpio.gz
done
