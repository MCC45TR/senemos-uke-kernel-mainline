#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Check the host-side packaging and guest dependencies before a long build.
set -Eeuo pipefail
export LC_ALL=C
for tool in bootconfig rpm rpmkeys rpm2cpio gpg gpgconf openssl readelf strings perl modinfo cpio jq gzip zstd \
            xz tar timeout sha256sum findmnt unshare rustc; do
    command -v "$tool" >/dev/null || { echo "Missing $tool" >&2;exit 1; }
done
if [[ ${1:-} != --verify-production ]];then
    [[ -s $SENEMOS_HOST_SDK/lib64/libc.a || -s /usr/lib64/libc.a ]] || {
        echo "Missing host glibc-static in the host SDK or /usr/lib64" >&2;exit 1
    }
    for tool in rpmbuild rpmsign patchelf clang ld.lld rustfmt bindgen patch gcc g++ newuidmap newgidmap;do
        command -v "$tool" >/dev/null || { echo "Missing $tool" >&2;exit 1; }
    done
fi
disk=$(realpath -e "$SENEMOS_VM_DISK")
[[ $disk != *,* && -s $disk && -f $disk && ! -w $disk ]] || {
    echo 'Expected a read-only Fedora guest disk' >&2;exit 1
}
qemu=$SENEMOS_VM_ROOT/usr/bin/qemu-system-aarch64
[[ -x $qemu && -d $SENEMOS_VM_ROOT/usr/share/qemu ]]
hash=$(sha256sum "$qemu" "$SENEMOS_VM_FEDORA_DTB" "$SENEMOS_VM_FEDORA_INITRD" \
    "$SENEMOS_VM_CHARGE_DTB" "$SENEMOS_VM_CHARGE_INITRD" |cut -d' ' -f1 |sha256sum |cut -d' ' -f1)
[[ $hash == "$SENEMOS_VM_DIGEST" ]] || { echo 'VM fixture digest mismatch' >&2;exit 1; }
LD_LIBRARY_PATH="$SENEMOS_VM_ROOT/usr/lib64" "$qemu" --version >/dev/null
