#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Offline only. Compare synthetic, keyless ARM64 ioctl headers to the
# prepared Senemos UAPI and run the host-side Uke conversion tests.
set -Eeuo pipefail
export LC_ALL=C GIT_NO_LAZY_FETCH=1
umask 077
[[ $# == 2 ]] || { echo "Usage: $0 ANDROID_ROOT LINUX_SOURCE" >&2;exit 2; }
repo=$(cd "$(dirname "$0")/../.." && pwd)
projects=$(realpath -e "$1/.repo/projects")
linux=$(realpath -e "$2")
compat=$repo/kernel/patches/boot/uke-axion-memory-738
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
# Bind both choices of KeyType to the reviewed vold and bionic definitions.
for file in KeyUtil.cpp MetadataCrypt.cpp;do
    git --git-dir="$projects/system/vold.git" show "HEAD:$file" >"$file"
done
uapi=libc/kernel/uapi
git --git-dir="$projects/bionic.git" archive HEAD \
    "$uapi"/linux/{fscrypt,ioctl,types,posix_types,stddef}.h \
    "$uapi"/asm-arm64/asm/{ioctl,types,posix_types,bitsperlong}.h \
    "$uapi"/asm-generic/{ioctl,types,posix_types,bitsperlong,int-ll64}.h | tar -xf -
sha256sum --strict --quiet -c - <<'SUM'
2a7cead2b3f4a0dd55e34e9cceed1ed15ff6c037c851994fafa8eb1d41efb7ac  KeyUtil.cpp
bd8ae774de8dff3443d64bb3255379d19e618cc8297f1598eefdf7a744c4dd54  MetadataCrypt.cpp
755f514b05f06cc2d4c891fa348074bae1b47ac8d6b78bf200eb66a284fad5ff  libc/kernel/uapi/linux/fscrypt.h
SUM
cmp "$compat/uke-vold.h" "$linux/fs/crypto/uke-vold.h"
grep -Fq 'uke_vold_key_flags(&arg,' "$linux/fs/crypto/keyring.c"
grep -Fq 'uke_wrapped_id_context(' "$linux/fs/crypto/keyring.c"
grep -Fq '!strcmp(opt_string, "wrappedkey_v0")' "$linux/drivers/md/dm-default-key.c"
install -Dm644 "$linux/include/uapi/linux/fscrypt.h" kernel/linux/fscrypt.h
cat >wire.c <<'C'
#include <linux/fscrypt.h>
_Static_assert(sizeof(struct fscrypt_add_key_arg) == 80, "ioctl header");
_Static_assert(FS_IOC_ADD_ENCRYPTION_KEY == 0xc0506617UL, "ioctl number");
__attribute__((section(".legacy")))
const struct fscrypt_add_key_arg legacy = {
    .key_spec.type = FSCRYPT_KEY_SPEC_TYPE_IDENTIFIER,
    .raw_size = 80,
#ifdef ANDROID_HEADER
    .__flags = __FSCRYPT_ADD_KEY_FLAG_HW_WRAPPED,
#else
    .__reserved[6] = FSCRYPT_ADD_KEY_FLAG_HW_WRAPPED,
#endif
};
__attribute__((section(".current")))
const struct fscrypt_add_key_arg current = {
    .key_spec.type = FSCRYPT_KEY_SPEC_TYPE_IDENTIFIER,
    .raw_size = 80,
    .flags = FSCRYPT_ADD_KEY_FLAG_HW_WRAPPED,
};
C
for side in android senemos; do
    flags=(-Ikernel)
    if [[ $side == android ]];then flags=(-DANDROID_HEADER);fi
    clang --target=aarch64-linux-android37 -std=gnu11 -Wall -Werror -nostdinc \
        "${flags[@]}" -I"$uapi/asm-arm64" -I"$uapi" -c wire.c -o "$side.o"
    for mode in legacy current;do
        llvm-objcopy --dump-section ".$mode=$side.$mode" "$side.o" "$side.copy"
        [[ $(stat -c%s "$side.$mode") == 80 ]]
    done
done
cmp android.legacy senemos.legacy
cmp android.current senemos.current
if cmp -s android.legacy android.current;then exit 1;fi
gcc -std=gnu11 -Wall -Wextra -Werror -O2 -Ikernel "$compat/vold-test.c" -o vold-test
./vold-test
echo 'PASS PenguinOS ARM64 legacy and current fscrypt request layouts and Senemos conversion tests'
