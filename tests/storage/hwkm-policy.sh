#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
here=$(dirname "$(realpath -e "$0")")
src=$(realpath "$here/../../boot/initramfs/hwkm-luks")
driver=$(realpath "$here/../../kernel/patches/uke-hwkm-luks-738")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
sed -n '/^static bool selected_root(/,/^static int process_slot/{ /^static int process_slot/!p; }' \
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
echo root=PARTLABEL=rescue >cmdline
bash uke-hwkm-generator normal gen late
[[ -z $(ls -A gen) ]]
arg='rd.uke.hwkm=12345678-1234-4234-a234-123456789abc'
for label in linux userdata; do
    echo "root=PARTLABEL=$label" >cmdline
    bash uke-hwkm-generator normal gen late
    grep -Fxq "What=/run/uke-selected-root" gen/sysroot.mount.d/95-uke-hwkm.conf
    grep -Fxq "ExecStart=/usr/lib/systemd/systemd-fsck /run/uke-selected-root" gen/systemd-fsck-root.service.d/95-uke-hwkm.conf
done
echo "root=PARTLABEL=userdata $arg" >cmdline
bash uke-hwkm-generator normal gen late
grep -Fxq 'What=/run/uke-selected-root' gen/sysroot.mount.d/95-uke-hwkm.conf
grep -Fxq 'ExecStart=/usr/libexec/uke-hwkm-root' gen/uke-root-guard.service.d/95-uke-hwkm.conf
# Refuse malformed selectors before the first device lookup.
sed -i '/^for compatible /i echo unexpected > device-lookup; exit 3' uke-hwkm-root
for args in "$arg" "root=PARTLABEL=super $arg" "root=PARTLABEL=userdata $arg $arg" \
            "root=PARTLABEL=userdata $arg root=/dev/sda" "root=PARTLABEL=userdata rd.uke.hwkm=bad"; do
    echo "$args" >cmdline
    if bash uke-hwkm-root; then exit 1; fi
    [[ ! -e device-lookup ]]
done
echo "Initrd selection and refusals passed"
for name in root-policy root-convert root-setup root-shutdown; do bash -n "$src/$name"; done
# Evaluate the same slot checks as the privileged tool without any block I/O.
sed -n '/^ready_slots() {/,/^}/p' "$src/root-setup" >slots
cat >>slots <<'SLOTS'
release=7.3.8-38-unstable
ukectl() { cat status; }
ready_slots
SLOTS
sed -i 's@/usr/libexec/senemos-uke/@tools/@' slots
mkdir -p tools/7.3.8-38-unstable tools/7.3.8-39-unstable mock
for path in tools/*; do
    for name in root-setup root-policy root-convert root-shutdown uke-hwkm-luks; do
        echo "$name" >"$path/$name"
        chmod 755 "$path/$name"
    done
done
cat >mock/rpm <<'RPM'
#!/usr/bin/bash
printf '%s 0 0 %s\n' "$3" "$(sha256sum <"$3"|cut -d' ' -f1)"
RPM
chmod 755 mock/rpm
export PATH="$PWD/mock:$PATH"
cat >baseline <<'JSON'
{"complete":true,"issues":[],"current_slot":"a","next_boot_slot":"a","pending_slot_switch":false,
 "kernel_approval":{"accepted_slot":"a","accepted_kernel":"7.3.8-38-unstable","accepted_kernel_verified":true,"running_kernel_approved":true},
 "slots":[{"slot":"a","bootable":true,"kernel_release":"7.3.8-38-unstable"},{"slot":"b","bootable":true,"kernel_release":"7.3.8-39-unstable"}]}
JSON
cp baseline status
bash -eu slots
for bad in '.current_slot="b"' '.pending_slot_switch=true' '.slots[1].bootable=false' \
           '.slots[1].kernel_release="7.3.8-37-unstable"' '.slots[1].slot="a"' \
           '.kernel_approval.running_kernel_approved=false' '.issues=["busy"]' '.slots[1].kernel_release="../unsafe"'; do
    jq "$bad" baseline >status
    if bash -eu slots; then exit 1; fi
done
echo "A/B support and approval checks passed"
