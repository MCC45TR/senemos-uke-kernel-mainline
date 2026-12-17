#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Exercise the packaged selector in a VM. Only the test guest uses the
# external initramfs, the input module and the synthetic registration.
set -Eeuo pipefail
export LC_ALL=C
umask 077
variant=packaged
if [[ ${1:-} == --source ]];then variant=source;shift;fi
[[ $# == 7 && $EUID != 0 && $(uname -m) == x86_64 && $3 =~ ^[a-f0-9]{64}$ && $6 =~ ^[a-f0-9]{64}$ ]] || {
    echo "Usage: $0 [--source] RPMDB CORE CORE_SHA DEV_KERNEL MODULE_TREE SENEMOS_TXT_SHA GEN_INIT_CPIO" >&2
    exit 2
}
test=$(dirname "$(realpath -e "$0")")
db=$(realpath -e "$1")
core=$(realpath -e "$2")
dev=$(realpath -e "$4")
tree=$(realpath -e "$5")
gen=$(realpath -e "$7")
qemu=$(realpath -e "${QEMU_SYSTEM_AARCH64:?Set the Uke QEMU path}")
sdk=$(realpath -e "${SENEMOS_ARM64_ROOT:?Set the Fedora ARM64 sysroot}")
gcc=("$sdk"/usr/lib/gcc/aarch64-redhat-linux/*)
[[ ${#gcc[@]} == 1 && -d ${gcc[0]} ]]
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
export TMPDIR=$work
(( $(df -B1 --output=avail .|tail -1)>4*1024*1024*1024 ))
awk '/^MemAvailable:/{ok=$2>5*1024*1024}END{exit !ok}' /proc/meminfo
digest(){ sha256sum <"$1"|cut -d' ' -f1; }
cp "$tree/senemos.txt" .
[[ $(digest senemos.txt) == "$6" ]]
grep -Fxq 'boot_profile=penguin-standalone-v4' senemos.txt
grep -Fxq 'release=7.3.9-uke-local' senemos.txt
cp --reflink=auto "$dev/Image" .
kernel=$PWD/Image
cp "$tree/modules.verified" .
for f in Image modules.verified;do grep -Fxq "$(digest "$f")  $f" senemos.txt;done
module=kernel/drivers/input/misc/uinput.ko
cp "$tree/system_dlkm/lib/modules/$module" uinput.ko
grep -Fxq "$(digest uinput.ko)  lib/modules/7.3.9-uke-local/$module" modules.verified
cp --reflink=auto "$core" core.rpm
[[ $(digest core.rpm) == "$3" ]]
rpmkeys --dbpath "$db" --checksig --verbose core.rpm >signature
grep -Eq 'OpenPGP .*signature, key fingerprint: [a-fA-F0-9]+: OK$' signature
info=$(rpm --dbpath "$db" -qp --qf '%{NAME} %{ARCH} %{VERSION} %{RELEASE}' core.rpm)
[[ $info =~ ^senemos-uke-linux-kernel-mainline-dev-core\ aarch64\ (7\.3\.[0-9]+)\ ([1-9][0-9]*)\.fc[0-9]+$ ]]
release=${BASH_REMATCH[1]}-${BASH_REMATCH[2]}-unstable
base=usr/lib/senemos/kernel-updates/$release
mod=usr/lib/modules/$release
rpm2cpio core.rpm|cpio --quiet -id --no-absolute-filenames "./$mod/System.map" "./$mod/uke-boot-selector" \
    "./$base/linux.img" "./$base/shared-signing-input/unified-boot-manifest.json"
bash "$test/../../tools/build/inspect-embedded-initramfs.sh" "$base/linux.img" "$mod/System.map" froot
jq -e --slurpfile r froot/receipt.json --arg release "$release" '
    .boot_profile=="systemd-shared-v1" and .boot==$r[0] and .release_id==$release and
    .android_bootstrap.profile_id=="penguin-uke-senemos"' "$base/shared-signing-input/unified-boot-manifest.json" >/dev/null
mkdir files
gzip -dc froot/initramfs.cpio.gz | (cd files;cpio -id --quiet --no-absolute-filenames \
    usr/libexec/uke-boot-selector usr/lib/ld-linux-aarch64.so.1 'usr/lib64/libgcc_s*.so.1' \
    'usr/lib64/libstdc++.so.6*' usr/lib64/libm.so.6 usr/lib64/libc.so.6)
cmp "$mod/uke-boot-selector" files/usr/libexec/uke-boot-selector
if [[ $variant == source ]];then
    clang++ --target=aarch64-linux-gnu --sysroot="$sdk" --gcc-install-dir="${gcc[0]}" -fuse-ld=lld \
        -std=c++17 -O2 -Wall -Wextra -Werror "$test/../../boot/image/boot-selector/main.cpp" -o selector
else
    cp files/usr/libexec/uke-boot-selector selector
fi
echo "Testing $variant selector"
sha256sum selector
clang++ --target=aarch64-linux-gnu --sysroot="$sdk" --gcc-install-dir="${gcc[0]}" -fuse-ld=lld \
    -static -std=c++20 -Wall -Wextra -Werror -Os "$test/android17-penguin-menu.cpp" -o init
cat >items <<'LIST'
dir /dev 0755 0 0
nod /dev/console 0600 0 0 c 5 1
dir /sys 0755 0 0
dir /proc 0755 0 0
dir /lib 0755 0 0
dir /lib64 0755 0 0
dir /etc 0755 0 0
dir /usr 0755 0 0
dir /usr/libexec 0755 0 0
file /etc/initrd-release senemos.txt 0644 0 0
file /etc/uke-shared-boot.profile senemos.txt 0644 0 0
file /init init 0755 0 0
slink /usr/libexec/uke-shared-boot /init 0777 0 0
file /selector selector 0755 0 0
file /uinput.ko uinput.ko 0644 0 0
file /lib/ld-linux-aarch64.so.1 files/usr/lib/ld-linux-aarch64.so.1 0755 0 0
LIST
for so in libc.so.6 libgcc_s.so.1 libm.so.6 libstdc++.so.6;do
    echo "file /lib64/$so files/usr/lib64/$so 0755 0 0" >>items
done
"$gen" -t 0 items |gzip -n >guest.gz
id=a15b00d1-0000-4000-a000-000000000001
g++ -std=c++20 -O2 -Wall -Wextra -Werror "$test/android17-penguin-state.cpp" -o seed
mkdir data;cd data
../seed "$id" "$(uuidgen)" "$(uuidgen)" "$(uuidgen)" "$(uuidgen)"
truncate -s 8M disk.raw
sfdisk -q --sector-size 4096 --no-reread --no-tell-kernel disk.raw <<GPT
label: gpt
start=256,size=1024,name=uke_boot_state,uuid=$id
GPT
dd if=state of=disk.raw bs=1M seek=1 conv=notrunc status=none
cd ..
sha256sum data/disk.raw >before
opts=(-cpu max -smp 2 -m 2G -accel tcg -nodefaults -no-reboot -nic none -display none -monitor none -serial stdio)
machine=virt,gic-version=3,virtio-mmio-transports=1
"$qemu" -machine "$machine,dumpdtb=virt.dtb" "${opts[@]}"
[[ $(fdtget virt.dtb /usb@1d84000 compatible) == generic-xhci &&
   $(fdtget -tx virt.dtb /flash@0 reg) == '0 0 0 800000 0 800000 0 800000' &&
   $(fdtget -tx virt.dtb /usb@1d84000 reg) == '0 1d84000 0 4000' &&
   $(fdtget -tx virt.dtb /usb@1d84000 interrupts) == '0 10 4' &&
   $(fdtget -tx virt.dtb /memory@40000000 reg) == '0 40000000 0 80000000' ]]
# A synthetic controller name only. The guest still runs the generic xHCI driver.
dtc -q -I dtb -O dts virt.dtb |awk '
    $1=="usb@1d84000" && $2=="{" {
        print "soc { compatible = \"simple-bus\"; #address-cells = <2>; #size-cells = <2>; ranges;"
        $1="ufshc@1d84000"; inside=1
    }
    { print }
    inside && /^[[:space:]]*};$/ { print "};";inside=0;n++ }
    END { if(n!=1 || inside)exit 1 }' |dtc -q -I dts -O dtb -o host.dtb
for prop in interrupts reg compatible;do
    [[ $(fdtget virt.dtb /usb@1d84000 "$prop") == "$(fdtget host.dtb /soc/ufshc@1d84000 "$prop")" ]]
done
fdtput -t s host.dtb / compatible xiaomi,uke qcom,sm7675 qcom,cliffs linux,dummy-virt
r=/reserved-memory
fdtput -c host.dtb "$r"
for key in '#address-cells' '#size-cells';do fdtput -t x host.dtb "$r" "$key" 2;done
fdtput host.dtb "$r" ranges
for key in "#address-cells" "#size-cells";do fdtput -t x host.dtb /chosen "$key" 2;done
fdtput host.dtb /chosen ranges
node=$r/framebuffer@90000000
fb=/chosen/framebuffer@90000000
fdtput -c host.dtb "$node" "$fb"
fdtput host.dtb "$node" no-map
for p in "$node" "$fb";do fdtput -t x host.dtb "$p" reg 0 90000000 0 2000000;done
fdtput -t s host.dtb "$fb" compatible simple-framebuffer
fdtput -t s host.dtb "$fb" format a8r8g8b8
fdtput -t i host.dtb "$fb" width 3200
fdtput -t i host.dtb "$fb" height 2136
fdtput -t i host.dtb "$fb" stride 12800
fdtput -t s host.dtb / model uke-qemu-menu-only
# Preserve the GPT, all unallocated bytes and every unrelated journal record.
cp --reflink=auto data/disk.raw original
for phase in 0 1 2 3;do
    fdtput -t s host.dtb /chosen uke-test-phase "$phase"
    timeout -k 3 65 "$qemu" -machine "$machine" "${opts[@]}" -kernel "$kernel" -initrd guest.gz -dtb host.dtb \
        -append 'console=ttyAMA0 loglevel=4 panic=2 rdinit=/init' \
        -drive if=none,id=os,format=raw,file=data/disk.raw,cache=writethrough \
        -device usb-storage,drive=os,logical_block_size=4096,physical_block_size=4096 >console 2>&1
    tr -d '\r' <console >log
    if grep -aqE 'Kernel panic|MENU_FAIL|BUG:|Oops:' log || ! grep -aFq 'reboot: Restarting system' log;then
        tail -15 log >&2
        exit 1
    fi
    grep -aE '^MENU_(ELAPSED|PASS) ' log|tee -a events
    # Five visible menus in the input phase, then only the last Fedora
    # preference. Skip missing Android, setup and one-shot selection.
    requests=(5 0 0 1)
    [[ $(grep -ac '^MENU_DRIVER_REQUEST$' log || :) == "${requests[phase]}" ]]
    if ((phase==0));then
        sha256sum --strict --quiet -c before
    else
        # The preference and update journals reside inside the 4 MiB state
        # partition. Verify the once-only request is on disk only after arm.
        # Compare the entire disk excluding only the two settings records,
        # the one-shot request and the first update record (all 4 KiB).
        previous=0
        for record in 256 384 512 768 2048;do
            cmp -i "$((previous*4096))" -n "$(((record-previous)*4096))" original data/disk.raw
            previous=$((record+1))
        done
        [[ $(stat -c%s data/disk.raw) == 8388608 ]]
        dd if=data/disk.raw bs=4096 skip=384 count=1 status=none >request
        if ((phase==1));then
            [[ $(head -c7 request) == UKENEXT ]]
            dd if=data/disk.raw bs=4096 skip=768 count=1 status=none >accepted
            if cmp -s -n 4096 accepted /dev/zero;then exit 1;fi
        else
            cmp -n 4096 request /dev/zero
            dd if=data/disk.raw bs=4096 skip=768 count=1 status=none|cmp - accepted
        fi
    fi
done
cat >expected <<'ROUTES'
MENU_PASS missing-android default automatic fedora
MENU_PASS both volume power fedora
MENU_PASS both default power android
MENU_PASS both default automatic android
MENU_PASS touch android
MENU_PASS touch fedora
MENU_PASS armed once android
MENU_PASS once default automatic android
MENU_PASS returned default automatic fedora
ROUTES
grep -aE '^MENU_PASS ' events|diff -u expected -
echo "PASS $variant menu, touch, one-shot Android selection and return to Fedora preference on a new VM boot"
