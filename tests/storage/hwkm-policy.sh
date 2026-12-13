#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
here=$(dirname "$(realpath -e "$0")")
src=$(realpath "$here/../../boot/initramfs/hwkm-luks")
driver=$(realpath "$here/../../kernel/patches/uke-hwkm-luks-738")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
sed -n '/^struct luks_work {/,/^static int process_slot/{ /^static int process_slot/!p; }' \
    "$driver/uke-hwkm-luks.c" >derive.inc
cc -std=gnu11 -O2 -Wall -Wextra -Werror -I. -I"$driver" "$here/hwkm-kdf.c" -lcrypto -o test
./test
echo "Kernel HKDF and provider refusal tests passed"
for f in uke-hwkm-root uke-hwkm-generator; do
    bash -n "$src/$f"
    sed -e 's@/proc/cmdline@cmdline@g' -e 's@/etc/initrd-release@initrd-release@g' "$src/$f" > "$f"
done
mkdir gen
touch initrd-release
echo 'root=PARTLABEL=userdata' >cmdline
bash uke-hwkm-generator normal gen late
[[ -z $(ls -A gen) ]]
arg='rd.uke.hwkm=12345678-1234-4234-a234-123456789abc'
echo "root=PARTLABEL=userdata $arg" >cmdline
bash uke-hwkm-generator normal gen late
grep -Fxq 'What=/dev/mapper/uke-root' gen/sysroot.mount.d/95-uke-hwkm.conf
grep -Fxq 'ExecStart=/usr/libexec/uke-hwkm-root' gen/uke-root-guard.service.d/95-uke-hwkm.conf
# Refuse malformed selectors before the first device lookup.
sed -i '/^for compatible /i echo unexpected > device-lookup; exit 3' uke-hwkm-root
for args in "$arg" "root=PARTLABEL=linux $arg" "root=PARTLABEL=userdata $arg $arg" \
            "root=PARTLABEL=userdata $arg root=/dev/sda" "root=PARTLABEL=userdata rd.uke.hwkm=bad"; do
    echo "$args" >cmdline
    if bash uke-hwkm-root; then exit 1; fi
    [[ ! -e device-lookup ]]
done
echo "Initrd selection and refusals passed"
