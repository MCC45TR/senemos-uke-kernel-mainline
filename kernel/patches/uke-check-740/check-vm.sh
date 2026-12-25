#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
umask 077
image_dir=$(realpath -e "$1")
release=$(<"$image_dir/kernel.release")
[[ $release =~ ^7\.4\.[0-9]+-uke-local$ ]]
test -s "$image_dir/Image"
test -s "$image_dir/modules.tar.zst"
awk '/^MemAvailable:/{exit ($2 < 4*1024*1024)}' /proc/meminfo
df -Pk /tmp | awk 'NR==2{exit ($4<2*1024*1024)}'
work=$(mktemp -d /tmp/uke-msm-arm64.XXXXXXXX)
trap 'cd /; find "$work" -xdev -depth -delete' EXIT
cd "$work"
mkdir -p root/sbin
tar --zstd -tf "$image_dir/modules.tar.zst" > module-paths
declare -A path_by_name seen
while IFS= read -r path; do
    name=${path##*/}
    name=${name%.ko}
    path_by_name[${name//-/_}]=$path
done < <(awk '/\.ko$/' module-paths)
need_module() {
    local name=${1//-/_} path child deps
    [[ ! ${seen[$name]+loaded} ]] || return 0
    path=${path_by_name[$name]}
    if [[ ! -f $path ]]; then
        tar --zstd -xf "$image_dir/modules.tar.zst" "$path"
    fi
    [[ $(modinfo -F vermagic "$path") == "$release "* && -n $(modinfo -F signer "$path") ]]
    seen[$name]=1
    deps=$(modinfo -F depends "$path")
    for child in ${deps//,/ }; do
        need_module "$child"
    done
    install -m 600 "$path" "root/$name.ko"
    printf '"/%s.ko",\n' "$name" >> modules.inc
}
need_module msm
for item in qcom_stats llcc-qcom qcom-sm7675-llcc-pmu ufs-qcom phy-qcom-qmp-ufs dispcc-sm8550 snd-compress snd-soc-hdmi-codec q6apm-dai q6apm-lpass-dais q6prm q6prm-clocks snd-soc-qcom-sdw snd-soc-lpass-rx-macro snd-soc-lpass-wsa-macro snd-soc-lpass-tx-macro snd-soc-lpass-va-macro fastrpc i2c-qcom-cci i2c-qcom-geni ir-spi phy-qcom-qmp-combo typec_ucsi ucsi_glink wcd939x-uke-typec snd-soc-wcd939x-sdw pinctrl-lpass-lpi pinctrl-palawan-lpass-lpi soundwire-qcom uke-audio-card qcom-iris sm7675-eva snd-q6apm hci_uart qcom_q6v5_pas;do need_module "$item";done
wc -l modules.inc
cat > init.c <<'C'
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <sys/reboot.h>
#include <sys/syscall.h>
#include <sys/utsname.h>
#include <unistd.h>

static const char *const modules[] = {
#include "modules.inc"
};

int main(void)
{
    struct utsname info;
    if (uname(&info) < 0)
        goto fail;
    printf("Booted %s on %s\n", info.release, info.machine);
    for (unsigned int i = 0; i < sizeof(modules) / sizeof(modules[0]); i++) {
        int fd = open(modules[i], O_RDONLY);
        if (fd < 0 || syscall(SYS_finit_module, fd, "", 0) < 0) {
            perror(modules[i]);
            goto fail;
        }
        close(fd);
        printf("Loaded %s\n", modules[i]);
    }
    puts("PASS ARM64 kernel and selected signed driver modules");
    goto shutdown;
fail:
    puts("FAIL ARM64 MSM smoke test");
shutdown:
    fflush(stdout);
    reboot(RB_POWER_OFF);
    return 1;
}
C
clang --target=aarch64-redhat-linux --sysroot="$SENEMOS_ARM64_ROOT" -fuse-ld=lld \
    -static -Wall -Wextra -Werror -O2 init.c -o root/sbin/init
truncate -s 224M system.raw
sfdisk -q --sector-size 4096 system.raw <<'GPT'
label: gpt
unit: sectors

start=256, size=49152, name="linux"
GPT
mke2fs -q -F -t ext4 -L UKE_LINUX -b 4096 -E offset=1048576 -d root system.raw 49152
qemu=$SENEMOS_VM_ROOT
env TMPDIR="$work" LD_LIBRARY_PATH="$qemu/usr/lib64" timeout -k 3s 75s \
    "$qemu/usr/bin/qemu-system-aarch64" -L "$qemu/usr/share/qemu" \
    -machine virt,dtb-randomness=off -cpu max -smp 2 -m 1024 -nographic \
    -monitor none -nic none -no-reboot -kernel "$image_dir/Image" \
    -dtb "$SENEMOS_VM_FEDORA_DTB" -append 'bootconfig console=ttyAMA0' \
    -drive if=none,id=qa,format=raw,file=system.raw \
    -device virtio-blk-device,drive=qa,logical_block_size=4096,physical_block_size=4096,serial=UKE-STORAGE-ROOT \
    </dev/null > serial.log 2>&1 ||
    { tail -55 serial.log; exit 1; }
grep -aF "Loaded /" serial.log
test "$(grep -acF "Loaded /" serial.log)" = "$(wc -l <modules.inc)"
grep -aF "Booted $release on aarch64" serial.log
grep -aF 'PASS ARM64 kernel and selected signed driver modules' serial.log || { tail -45 serial.log;exit 1; }
if grep -aqE 'FAIL ARM64 MSM|Kernel panic' serial.log; then
    tail -55 serial.log
    exit 1
fi
sha256sum "$image_dir/Image" lib/modules/"$release"/kernel/drivers/gpu/drm/msm/msm.ko
