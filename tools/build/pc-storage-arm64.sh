#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Boot the locally signed proof kernel with a private synthetic ext4 root.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ ( $# == 2 || $# == 3 ) && $2 =~ ^[0-9a-f]{64}$ && $EUID != 0 && $(uname -m) == x86_64 ]]
case ${3:---test-storage-arm64} in
    --test-drivers-arm64) devices=1 ;;
    --test-storage-arm64) devices=0 ;;
    *) exit 2 ;;
esac
state=$(realpath -e -- "$1")
digest=$2
here=$(dirname "$(realpath -e -- "$0")")
[[ $state == */.senemos-arm64 && -O $state && $(stat -c %a "$state") == 700 ]]
cd "$state"
[[ -d production && ! -L production && -O production && $(<production/.owner) == senemos-production-v1 ]]
[[ -d production-keys && ! -L production-keys && -O production-keys ]]
key=$(<production-keys/fingerprint)
[[ $key =~ ^[A-F0-9]{40}$ && $key == "$(<production/fingerprint)" ]]
release=$(<production/kernel.release)
[[ $release =~ ^7[.]3[.]8-[1-9][0-9]*-unstable$ ]]
version=${release%-unstable}.fc46
family=senemos-uke-linux-kernel-mainline-unstable
core=$state/production/rpms/$family-core-$version.aarch64.rpm
[[ -f $core && ! -L $core && $(sha256sum <"$core" |cut -d' ' -f1) == "$digest" ]] || {
    echo 'Expected the independently pinned local core RPM.' >&2
    exit 1
}
# This read-only test can run while the next kernel is compiling. All input
# checks are repeated before success in case production was replaced.
ar=$(realpath -e "$SENEMOS_ARM64_ROOT")
sdk=$ar/usr/lib/sysimage/rpm/rpmdb.sqlite
[[ $(<"$ar/.senemos-ready") == "$(sha256sum <"$sdk" |cut -d' ' -f1)" ]]
bash "$here/pc-prerequisites.sh" --verify-production
for tool in clang ld.lld cryptsetup sfdisk mke2fs e2fsck debugfs;do command -v "$tool" >/dev/null;done
[[ $(stat -fc %T /tmp) == tmpfs ]]
df -Pk /tmp |awk 'NR==2 {exit $4<2048*1024}'
df -Pi /tmp |awk 'NR==2 && $2 {exit $4<2048}'
awk '/^MemAvailable:/ {ok=$2>=4*1024*1024} END {exit !ok}' /proc/meminfo
bash "$here/pc-cache.sh" before
work=$(mktemp -d /tmp/uke-storage.XXXXXXXX)
cleanup() {
    local rc=$?
    trap - EXIT
    if (( rc != 0 )) && [[ -f $work/serial ]];then
        grep -aE '^UKE_|Kernel panic|Entering emergency mode|terminating on signal' "$work/serial" |
            tail -12 |cut -c1-160 >&2 || :
    fi
    cd /
    find "$work" -xdev -depth -delete || rc=1
    bash "$here/pc-cache.sh" after || rc=1
    exit "$rc"
}
trap cleanup EXIT
trap 'exit 130' INT TERM HUP
cd "$work"
mkdir trust
rpmkeys --dbpath "$work/trust" --import "$state/production/signing.asc"
rpmkeys --dbpath "$work/trust" -Kv "$core" >signature
grep -Fiq "key fingerprint: $key: OK" signature
grep -Fq 'Payload SHA256 digest: OK' signature
identity=$(rpm --dbpath "$work/trust" -qp --qf '%{NAME}-%{VERSION}-%{RELEASE}.%{ARCH} %{SOURCERPM}' "$core")
[[ $identity == "$family-core-$version.aarch64 $family-$version.src.rpm" ]]
proof=usr/share/senemos/uke/$release/unified
modules=usr/lib/modules/$release
files=(kernel/lib/crypto/libmd5.ko.zst kernel/drivers/md/dm-{mod,crypt}.ko.zst)
if (( devices ));then
    files+=(kernel/drivers/{dma-buf/heaps/system_heap,block/zram/zram}.ko.zst
            kernel/lib/{842/842_compress,842/842_decompress,lz4/lz4hc_compress}.ko.zst
            kernel/net/netfilter/xt_connbytes.ko.zst)
    files+=(kernel/drivers/hid/{uhid,hid-{microsoft,sony,nintendo,playstation}}.ko.zst
            kernel/drivers/input/{joystick/xpad,ff-memless,joydev}.ko.zst
            kernel/drivers/leds/led-class-multicolor.ko.zst
            kernel/sound/{soundcore,core/snd,core/snd-{timer,pcm,seq-device,rawmidi,hwdep}}.ko.zst
            kernel/sound/usb/snd-{usbmidi-lib,usb-audio}.ko.zst)
fi
rpm2cpio "$core" |cpio --quiet --no-absolute-filenames --no-preserve-owner -idm \
    "./$proof/*" "${files[@]/#/.\/$modules\/}"
(cd "$proof";sha256sum --strict --quiet -c SHA256SUMS)
manifest=$proof/unified-boot-manifest.json
jq -e --arg k "$release" '.release_id==$k and .architecture=="aarch64" and .proof_only==true' "$manifest" >/dev/null
bytes=$(jq -er '.boot.kernel_bytes|numbers|select(.>0 and .<134217728)' "$manifest")
dd if="$proof/senemos-uke-unified.boot.img" of=Image iflag=skip_bytes,count_bytes \
    skip=4096 count="$bytes" bs=1M status=none
[[ $(sha256sum <Image|cut -d' ' -f1) == "$(jq -er .boot.kernel_sha256 "$manifest")" ]]
for flag in FS_ENCRYPTION FS_ENCRYPTION_INLINE_CRYPT BLK_INLINE_ENCRYPTION_FALLBACK MODULE_SIG_FORCE;do
    grep -Fxq "CONFIG_$flag=y" "$proof/.config"
done
grep -Fxq 'CONFIG_DM_CRYPT=m' "$proof/.config"
mkdir -p root/{dev,sys,proc,run,etc,usr/lib,usr/lib64,sbin,tmp,mnt,var/lib,modules}
cp "$ar/usr/lib/os-release" root/usr/lib/os-release
ln -s ../usr/lib/os-release root/etc/os-release
ln -s usr/lib root/lib
ln -s usr/lib64 root/lib64
cp "$ar/usr/lib/ld-linux-aarch64.so.1" root/usr/lib/
for n in libcryptsetup.so.12 libdevmapper.so.1.02 libcrypto.so.4 libuuid.so.1 libjson-c.so.5 \
         libblkid.so.1 libc.so.6 libselinux.so.1 libm.so.6 libz.so.1 libpcre2-8.so.0 libgcc_s.so.1;do
    cp -L "$ar/usr/lib64/$n" root/usr/lib64/
done
for f in "${files[@]}";do
    hash=$(awk -v path="$f" '$2==path {print $1}' "$proof/modules.sha256")
    [[ $hash =~ ^[0-9a-f]{64}$ && $hash == "$(sha256sum <"$modules/$f" |cut -d' ' -f1)" ]]
    zstd -qdc "$modules/$f" >"root/modules/$(basename "$f" .zst)"
done
extra=()
usb=()
if (( devices ));then
    cp -L "$ar/usr/lib64/libasound.so.2" root/usr/lib64/
    echo 'pcm.guest { type hw card 0 device 0 }' >root/etc/guest-alsa.conf
    extra=(-DTEST_PERIPHERALS "$here/../../tests/oss/pc-memory.c" "$here/../../tests/oss/pc-peripherals.c" -l:libasound.so.2)
    usb=(-device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0
         -audiodev none,id=silence -device usb-audio,bus=xhci.0,audiodev=silence)
fi
if [[ ${UKE_HWKM_FIXTURE:-0} == 1 ]]; then
    bash "$here/../../tests/storage/build-hwkm-fixture.sh" "$here/../.." "$ar"
    extra+=(-DUKE_HWKM_FIXTURE)
fi
clang --target=aarch64-redhat-linux --sysroot="$ar" -fuse-ld=lld -Wall -Wextra -Werror \
    --gcc-install-dir="$ar/usr/lib/gcc/aarch64-redhat-linux/16" \
    -L"$ar/usr/lib64" -Wl,-rpath-link,"$ar/usr/lib64" \
    "$here/../../tests/storage/pc-crypto-guest.c" "${extra[@]}" \
    -l:libcryptsetup.so.12 -l:libdevmapper.so.1.02 -o root/sbin/init
readelf -h root/sbin/init |grep -Eq 'Machine: +AArch64$'
# Synthetic random keys only. No host block devices, mapped volumes, mounts
# or user credentials. KDF costs bound the emulation workload.
for f in primary secondary invalid;do head -c32 /dev/urandom >"root/$f";done
truncate -s 64M data.luks
kdf=(--pbkdf argon2id --pbkdf-force-iterations 4 --pbkdf-memory 32768 --pbkdf-parallel 1)
cryptsetup luksFormat --type luks2 -q --sector-size 4096 "${kdf[@]}" --key-file root/primary data.luks
if [[ ${UKE_HWKM_FIXTURE:-0} == 1 ]]; then
    truncate -s 64M hwkm.luks
    head -c4096 /dev/urandom >root/hwkm-reference
    cryptsetup luksFormat --type luks2 -q --sector-size 4096 "${kdf[@]}" --key-file root/primary hwkm.luks
fi
cryptsetup luksAddKey --key-file root/primary "${kdf[@]}" data.luks root/secondary
cryptsetup luksHeaderBackup data.luks --header-backup-file header
truncate -s 16M root/blank.ext4
mke2fs -q -t ext4 -F -b 4096 root/blank.ext4
truncate -s 64M data.raw
mke2fs -q -t ext4 -F -b 4096 -O encrypt data.raw
if [[ ${UKE_HWKM_FIXTURE:-0} == 1 ]]; then truncate -s 290M system.raw; else truncate -s 226M system.raw; fi
sfdisk -q --sector-size 4096 system.raw <<'GPT'
label: gpt
unit: sectors

start=256, size=23552, name="linux"
start=24576, size=16384, name="uke-fbe"
start=40960, size=16384, name="uke-fde"
GPT
if [[ ${UKE_HWKM_FIXTURE:-0} == 1 ]]; then
    echo "start=57344, size=16384, name=uke-hwkm" | sfdisk --append -q --sector-size 4096 system.raw
    dd if=hwkm.luks of=system.raw bs=1M seek=224 conv=notrunc,sparse status=none
fi
mke2fs -q -F -t ext4 -L UKE_LINUX -b 4096 -E offset=1048576 -d root system.raw 23552
dd if=data.raw of=system.raw bs=1M seek=96 conv=notrunc,sparse status=none
dd if=data.luks of=system.raw bs=1M seek=160 conv=notrunc,sparse status=none
qemu=$SENEMOS_VM_ROOT
boot_storage_vm() {
TMPDIR=$work LD_LIBRARY_PATH=$qemu/usr/lib64 timeout -k 3s 210s \
    "$qemu/usr/bin/qemu-system-aarch64" -L "$qemu/usr/share/qemu" \
    -machine virt,dtb-randomness=off -cpu max -smp 2 -m 1536 -nographic \
    -monitor none -nic none -no-reboot -dtb "$SENEMOS_VM_FEDORA_DTB" "${usb[@]}" \
    -kernel Image -initrd "$SENEMOS_VM_FEDORA_INITRD" -append 'bootconfig console=ttyAMA0' \
    -drive if=none,id=qa,format=raw,file=system.raw \
    -device virtio-blk-device,drive=qa,logical_block_size=4096,physical_block_size=4096,serial=UKE-STORAGE-ROOT \
    </dev/null >serial 2>&1
}
boot_storage_vm
tr -d '\r' <serial >console
if grep -aqE 'UKE_FAIL|Kernel panic|BUG:|WARNING: CPU:|Oops:' console;then exit 1;fi
for milestone in "Linux version $release " 'handing PID 1 to Linux (linux)' \
    'fscrypt: AES-256-XTS using blk-crypto-fallback' 'reboot: Power down';do
    grep -aFq "$milestone" console
done
grep -a '^UKE_' console >observed
cat >expected <<RESULT
UKE_STORAGE_GUEST $release
UKE_FBE_OK v2 AES-XTS CTS busy remount absent wrong recovered removed
UKE_DM_MODULES_OK
UKE_DM_INVALID -1
UKE_DM_PRIMARY 0
UKE_DM_RECOVERY 1
UKE_FDE_OK LUKS2 ext4 wrong primary close recovery read close
RESULT
if [[ ${UKE_HWKM_FIXTURE:-0} == 1 ]]; then
    printf "UKE_HWKM_LUKS_REFUSED\n%.0s" 1 2 3 4 >>expected
    echo "UKE_HWKM_FIXTURE_OK recovery wrong-device wrong-uuid repeat-open" >>expected
    dd if=system.raw of=hwkm.luks bs=1M skip=224 count=64 status=none
    cryptsetup open --type luks2 --test-passphrase --key-slot 0 --key-file root/primary hwkm.luks
    cryptsetup token export --token-id 0 hwkm.luks | jq -e '.type=="uke-hwkm-v1" and .keyslots==["1"] and (.wrapped|length)==200' >/dev/null
fi
if (( devices ));then
    cat >>expected <<'RESULT'
UKE_HEAP_OK system 8 sizes dup mmap sync release
UKE_ZRAM_OK 7 algorithms 448 pages write compress read reset
UKE_CONNBYTES_OK ipv4 ipv6 registration
UKE_USB_HID_OK xhci keyboard
UKE_GAME_MODULES_OK xpad microsoft sony playstation nintendo
UKE_GAMEPAD_OK evdev joydev axes button rumble start stop
UKE_USB_AUDIO_OK stereo 48000 Hz 15360 frames drain
UKE_PEN_OK 8192 levels duplicate range close reopen unplug
RESULT
    grep -aFq 'microsoft 0005:045E:02FD.' console
    grep -aFq 'xiaomi 0005:0022:4D80.' console
    grep -aFq 'registered new interface driver snd-usb-audio' console
fi
cmp expected observed
if [[ ${UKE_HWKM_FIXTURE:-0} == 1 ]]; then
    mv serial first-boot.log
    boot_storage_vm
    tr -d "\r" <serial >second-console
    if grep -aqE "UKE_FAIL|Kernel panic|BUG:|WARNING: CPU:|Oops:" second-console; then exit 1; fi
    grep -aFq "reboot: Power down" second-console
    grep -a "^UKE_" second-console >second-observed
    printf "UKE_STORAGE_GUEST %s\nUKE_HWKM_SECOND_BOOT_OK auto-open ext4 read close\n" "$release" |cmp - second-observed
    cat second-observed
fi
dd if=system.raw of=inspect.fs bs=1M skip=96 count=64 status=none
dd if=system.raw of=inspect.luks bs=1M skip=160 count=64 status=none
e2fsck -fn inspect.fs >fsck.log 2>&1
debugfs -R 'stat /data' inspect.fs >stat.log 2>&1
grep -Fq 'Type: directory' stat.log
cryptsetup open --type luks2 --test-passphrase --header header --key-file root/secondary inspect.luks
for token in uke-private-{data-96c1e3ce,name-7152c314} uke-volume-{data-d8f6ebde,name-739aa4f4};do
    grep -aFq "$token" root/sbin/init
    rc=0
    grep -aFq "$token" inspect.fs inspect.luks || rc=$?
    [[ $rc == 1 ]]
done
[[ $(sha256sum <"$core" |cut -d' ' -f1) == "$digest" ]]
[[ $(<"$ar/.senemos-ready") == "$(sha256sum <"$sdk" |cut -d' ' -f1)" ]]
cat observed
echo "PASS $release core $digest with signed modules, backup header, ext4 consistency and four raw marker checks"
echo 'Virtual hardware only. Storage uses software fallback. No UFS, TEE or encrypted-root validation.'
