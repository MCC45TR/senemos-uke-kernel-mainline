#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# PC only. Use the verified local ARM64 development build, Fedora sysroot,
# VM runtime and matching verified ARM64 cryptsetup executable. Only the
# second partition of a new private regular file is converted.
set -Eeuo pipefail
umask 077
[[ $# == 2 && $EUID != 0 && $(uname -m) == x86_64 ]]
K=$(realpath -e "$(dirname "$0")/../..")
I=$K/boot/initramfs/hwkm-luks
out=$(realpath -e "$1")
cli=$(realpath -e "$2")
ar=$(realpath -e "$SENEMOS_ARM64_ROOT")
[[ $(<"$out/kernel.release") == 7.3.8-uke-local && -f $cli ]]
readelf -h "$cli" |grep -Eq 'Machine: +AArch64$'
(cd "$out"; sha256sum --strict --quiet -c SHA256SUMS)
[[ $(stat -fc %T /tmp) == tmpfs ]]
df -Pk /tmp |awk 'NR==2 {exit $4<1048576}'
df -Pi /tmp |awk 'NR==2 && $2 {exit $4<2048}'
awk '/^MemAvailable:/ {ok=$2>=4*1024*1024} END {exit !ok}' /proc/meminfo
cross=(clang++ --target=aarch64-redhat-linux --sysroot="$ar" -fuse-ld=lld
    --gcc-install-dir="$ar/usr/lib/gcc/aarch64-redhat-linux/16" -L"$ar/usr/lib64"
    -Wl,-rpath-link,"$ar/usr/lib64" -O1 -std=c++20 -Wall -Wextra -Werror
    -I"$K/kernel/patches/uke-hwkm-luks-738")
work=$(mktemp -d /tmp/uke-migrate.XXXXXXXX)
cd "$work"
cleanup() {
    local rc=$?
    if [[ $rc != 0 && -f serial ]]; then tail -25 serial | cut -c1-160 >&2; fi
    cd /
    find "$work" -depth -delete
    exit "$rc"
}
trap cleanup EXIT
cp "$out/Image" .
mkdir -p root/{modules,usr/bin,mnt,recovery,dev,proc,sys,run,etc,var/lib,tmp,usr/lib,usr/lib64}
ln -s usr/lib root/lib; ln -s usr/lib64 root/lib64; ln -s usr/bin root/bin; ln -s usr/bin root/sbin
cp "$ar/usr/lib/ld-linux-aarch64.so.1" root/usr/lib/
cp "$cli" root/usr/bin/cryptsetup; chmod 755 root/usr/bin/cryptsetup
for name in bash mountpoint unlink cp touch df ln grep awk cat mount umount blkid blockdev e2fsck resize2fs dumpe2fs ls wc insmod head sync cmp stat readlink mkdir sleep dmsetup;do
    cp -L "$ar/usr/bin/$name" "root/usr/bin/$name"
done
cat >init.c <<'END'
#include <unistd.h>
#include <sys/reboot.h>
#include <sys/mount.h>
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
int main(void) {
    if(getpid()!=1)return 1;
    int fd=open("/dev/ttyAMA0",O_RDWR);
    if(fd<0)return 1;
    dup2(fd,0); dup2(fd,1); dup2(fd,2);
    mount("proc","/proc","proc",0,NULL);
    mount("sysfs","/sys","sysfs",0,NULL);
    mount("tmpfs","/run","tmpfs",0,NULL);
    int result=system("/bin/bash /guest");
    if (!result && access("/run/ready",F_OK)==0) {
        if (chdir("/run/restart") || chroot(".") || chdir("/")) return 3;
        execl("/usr/bin/bash", "bash", "/shutdown", "reboot", nullptr);
        return 4;
    }
    dprintf(1,"GUEST_END %d\n",result);
    sync(); reboot(RB_POWER_OFF);
    return 1;
}
END
ln -s bash root/usr/bin/sh
"${cross[@]}" -x c++ init.c -o root/usr/bin/init
"${cross[@]}" -DUKE_HWKM_OFFLINE "$I/hwkm-luks.cpp" "$K/tests/storage/hwkm-fixture.cpp" -l:libcryptsetup.so.12 -l:libdevmapper.so.1.02 -lcrypto -o root/usr/bin/uke-hwkm-luks
for f in lib/crypto/libmd5 drivers/md/dm-mod drivers/md/dm-crypt; do
  tar --zstd -xOf "$out/modules.tar.zst" "lib/modules/7.3.8-uke-local/kernel/$f.ko" >"root/modules/${f##*/}.ko"
done
cp "$ar/usr/lib/os-release" root/usr/lib/
ln -s ../usr/lib/os-release root/etc/os-release
deps() {
  local n
  for n in $(readelf -d "$@"|awk '/NEEDED/ {gsub(/[][]/,"");print $5}'|sort -u); do
    [[ -e root/usr/lib64/$n || -e root/usr/lib/$n ]] && continue
    cp -L "$ar/usr/lib64/$n" root/usr/lib64/
    deps root/usr/lib64/"$n"
  done
}
deps root/usr/bin/*
sed '/^\[\[ \$# == 0/,$d' "$I/root-convert" >root/worker
# Retain the production mount admission checks after hardware discovery.
sed -n '/^kind=/,$p' "$I/uke-hwkm-root" |sed \
    -e 's@/usr/libexec/uke-hwkm-luks@/usr/bin/uke-hwkm-luks@' \
    -e '/^modprobe /d; /^udevadm /d; /^\[\[ -c \/dev\/uke-hwkm-luks/d' >root/admit
cp "$I/root-shutdown" root/shutdown
sed 's@-c /dev/uke-hwkm-luks@-c /dev/null@' "$I/root-convert" >root/root-convert
cp "$I/root-policy" root/root-policy
# Supply only the board-specific devices and power state for this VM.
cat >> root/root-policy <<'END'
select_root() { disk=/dev/vda2; partition=test; }
power_ready() { :; }
select_backup() { external=/dev/vda3; backup_id=$(blkid -p -s UUID -o value "$external"); }
END
cat >root/guest <<'END'
set -euo pipefail
export PATH=/usr/bin
umask 077
source /worker
for f in libmd5 dm-mod dm-crypt;do insmod "/modules/$f.ko";done
disk=/dev/vda2
helper=/usr/bin/uke-hwkm-luks
fsid=$(</fsid)
partuuid=$(blkid -p -s PART_ENTRY_UUID -o value "$disk")
backup=$(blkid -p -s UUID -o value /dev/vda3)
offline_only "$disk"
rd=/run/restart
mkdir -p "$rd"/{private,oldroot,run,dev,proc,sys,tmp,etc,recovery,var/lib}
cp -a /usr /bin /lib /lib64 /sbin /root-* /shutdown "$rd/"
cat /secret >"$rd/private/recovery"
if [[ $(blkid -p -s TYPE -o value "$disk") == ext4 ]]; then
    mount -o ro "$disk" "$rd/oldroot"
    if bash -ec 'source /worker; offline_only /dev/vda2'; then exit 1; fi
    cmp /reference "$rd/oldroot/reference"
    if [[ -e /encrypted ]]; then
        [[ $(blkid -p -s UUID -o value "$disk") == "$fsid" ]]
        echo UKE_DECRYPTED
        exit 0
    fi
    echo "encrypt test $partuuid $fsid - -" > "$rd/private/request"
    touch /encrypted
    echo UKE_ENCRYPTING
else
    luksid=$(cryptsetup luksUUID "$disk")
    if cryptsetup open --test-passphrase --key-slot 0 --key-file /wrong "$disk"; then exit 1; fi
    if FIXTURE_WRONG=yes "$helper" open "$disk" "$luksid"; then exit 1; fi
    [[ ! -e /dev/mapper/uke-root ]]
    candidate=$disk
    uuids=0
    source /admit
    [[ $(</sys/class/block/dm-0/dm/suspended) == 0 ]]
    [[ $(</run/uke-hwkm-active) == "$(< /sys/class/block/dm-0/dev) $(< /sys/class/block/vda2/dev) ${luksid//-/}" ]]
    mount -o ro /run/uke-selected-root "$rd/oldroot"
    cmp /reference "$rd/oldroot/reference"
    echo "decrypt test $partuuid $fsid $luksid $backup" > "$rd/private/request"
    echo UKE_OPENED
fi
for name in sys dev proc; do mount --bind "/$name" "$rd/oldroot/$name"; done
touch /run/ready
END
mkdir -p data/{dev,sys,proc,etc}
head -c 524288 /dev/urandom >data/reference
cp data/reference root/reference
head -c 20 /dev/urandom >root/secret
head -c 20 /dev/urandom >root/wrong
cat /proc/sys/kernel/random/uuid >root/fsid
truncate -s 480M system.raw
sfdisk -q --sector-size 4096 system.raw <<'GPT'
label: gpt
unit: sectors

start=256,size=32768,name="linux"
start=33280,size=32768,name="test"
start=66560,size=49152,name="recovery"
GPT
mke2fs -q -F -t ext4 -L UKE_LINUX -b 4096 -E offset=1048576 -d root system.raw 32768
mke2fs -q -F -t ext4 -L UKE_LINUX -U "$(<root/fsid)" -b 4096 -E offset=136314880 -d data system.raw 32768
mke2fs -q -F -t ext4 -L UKE_RECOVERY -b 4096 -E offset=272629760 -U random system.raw 49152
qemu=$SENEMOS_VM_ROOT
for step in UKE_ENCRYPTING UKE_OPENED UKE_DECRYPTED; do
    TMPDIR=$work LD_LIBRARY_PATH=$qemu/usr/lib64 timeout -k 3s 210s \
        "$qemu/usr/bin/qemu-system-aarch64" -L "$qemu/usr/share/qemu" \
        -machine virt,dtb-randomness=off -cpu max -smp 2 -m 1536 -nographic \
        -monitor none -nic none -no-reboot -dtb "$SENEMOS_VM_FEDORA_DTB" \
        -kernel Image -initrd "$SENEMOS_VM_FEDORA_INITRD" -append 'bootconfig console=ttyAMA0' \
        -drive if=none,id=qa,format=raw,file=system.raw \
        -device virtio-blk-device,drive=qa,logical_block_size=4096,physical_block_size=4096,serial=UKE-STORAGE-ROOT \
        </dev/null >serial 2>&1
    tr -d '\r' <serial >console
    if [[ $step == UKE_DECRYPTED ]]; then grep -aFxq "GUEST_END 0" console; else grep -aFx UKE_ROOT_CONVERSION_VERIFIED console; fi
    if [[ $step == UKE_OPENED ]]; then grep -aFx UKE_HWKM_LUKS_ADMITTED console; fi
    grep -aFx "$step" console
    if grep -aqE 'Kernel panic|BUG:|WARNING: CPU:|Oops:' console; then exit 1; fi
done
echo 'PASS ARM64 ext4 conversion and three-boot shutdown and admission with simulated HWKM.'
