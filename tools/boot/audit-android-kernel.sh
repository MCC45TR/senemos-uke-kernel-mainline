#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Inspect one local Senemos output on a PC, without booting or loading modules.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 3 ]] || { echo "Usage: ${0##*/} LINUX_SOURCE SENEMOS_OUTPUT native|hosted|both" >&2; exit 2; }
linux=$(realpath -e -- "$1")
root=$(realpath -e -- "$2")
mode=$3
[[ $mode == native || $mode == hosted || $mode == both ]] || exit 2
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
cp --reflink=auto -- "$root"/{SHA256SUMS,Image,sm7675-xiaomi-uke.dtb,kernel.release,config,signing_key.x509,modules.tar.zst} .
sha256sum Image sm7675-xiaomi-uke.dtb kernel.release config signing_key.x509 modules.tar.zst > selected
while read -r sum path; do
    grep -Fxq "$sum  $path" SHA256SUMS || { echo "Mismatched $path" >&2; exit 1; }
done <selected
release=$(<kernel.release)
[[ $release =~ ^7\.3\.[0-9]+-uke-local$ ]]
[[ $("${FDTGET:-fdtget}" -t s sm7675-xiaomi-uke.dtb / compatible) == 'xiaomi,uke qcom,sm7675' ]]
bash "$linux/scripts/extract-ikconfig" Image | cmp - config
printf 'Image %s, release %s, xiaomi,uke qcom,sm7675\n' "$(sha256sum <Image | cut -d' ' -f1)" "$release"
declare -a modules=()
failed=0
check_features() {
    local item name module
    for item in "$@"; do
        name=CONFIG_${item%%:*}
        module=${item#*:}
        if grep -Fxq "$name=y" config; then continue; fi
        if [[ $module != "$item" ]] && grep -Fxq "$name=m" config; then
            modules+=("lib/modules/$release/kernel/$module.ko")
        else
            echo "Missing $name for $group" >&2
            failed=1
        fi
    done
    printf '%s checked %d kernel options\n' "$group" "$#"
}
group=common
check_features ARM64 ARM64_4K_PAGES MODULE_SIG_FORCE SECURITY_SELINUX SECCOMP_FILTER \
    CGROUPS MEMCG CPUSETS BPF_SYSCALL MEMFD_CREATE TMPFS_XATTR ANDROID_BINDER_IPC \
    ANDROID_BINDERFS INPUT_EVDEV DMA_SHARED_BUFFER DMABUF_HEAPS_SYSTEM:drivers/dma-buf/heaps/system_heap \
    DRM DRM_MSM:drivers/gpu/drm/msm/msm DRM_MSM_DPU DRM_MSM_DP DRM_MSM_DSI \
    DRM_PANEL_XIAOMI_O82:drivers/gpu/drm/panel/panel-xiaomi-o82 \
    TOUCHSCREEN_NT36532_UKE:drivers/input/touchscreen/nt36532-uke/nt36532-uke-touch \
    EROFS_FS:fs/erofs/erofs FUSE_FS:fs/fuse/fuse
if [[ $mode != hosted ]]; then
    group=native
    check_features CPUSETS_V1 KEYBOARD_GPIO INPUT_PM8941_PWRKEY DRM_SIMPLEDRM DRM_FBDEV_EMULATION \
        SCSI_UFS_QCOM:drivers/ufs/host/ufs-qcom EXT4_FS F2FS_FS F2FS_FS_SECURITY \
        FS_ENCRYPTION FS_ENCRYPTION_INLINE_CRYPT BLK_INLINE_ENCRYPTION FS_VERITY QUOTA \
        BLK_DEV_DM:drivers/md/dm-mod DM_DEFAULT_KEY:drivers/md/dm-default-key \
        DM_SNAPSHOT:drivers/md/dm-snapshot DM_VERITY:drivers/md/dm-verity DM_VERITY_FEC \
        QCOM_INLINE_CRYPTO_ENGINE:drivers/soc/qcom/qcom_ice QCOMTEE:drivers/tee/qcomtee/qcomtee
fi
if [[ $mode != native ]]; then
    group=hosted
    check_features NAMESPACES PID_NS USER_NS NET_NS UTS_NS IPC_NS CGROUP_BPF UNIX NETFILTER NF_NAT \
        BLK_DEV_LOOP OVERLAY_FS:fs/overlayfs/overlay INPUT_UINPUT:drivers/input/misc/uinput \
        BRIDGE:net/bridge/bridge VETH:drivers/net/veth NF_TABLES:net/netfilter/nf_tables
fi
((failed == 0)) || exit 1
if ((${#modules[@]})); then
    tar --zstd -xf modules.tar.zst --no-same-owner --no-same-permissions -- "${modules[@]}"
    openssl x509 -inform DER -in signing_key.x509 -out cert.pem
    for module in "${modules[@]}"; do
        [[ -f $module && ! -L $module && $(modinfo -F vermagic "$module") == "$release "* ]]
        [[ $(modinfo -F sig_hashalgo "$module") == sha256 ]]
        perl "$linux/scripts/extract-module-sig.pl" -0 "$module" >body 2>extract.log
        perl "$linux/scripts/extract-module-sig.pl" -s "$module" >signature.der 2>>extract.log
        openssl cms -verify -binary -inform DER -in signature.der -content body \
            -certfile cert.pem -nointern -noverify -out /dev/null 2>verify.log ||
            { echo "Module signature mismatch for $module" >&2; exit 1; }
    done
fi
printf 'Verified %d configured modules against the local build certificate.\n' "${#modules[@]}"
if grep -Fxq 'CONFIG_INITRAMFS_SOURCE=""' config; then
    echo 'No embedded initramfs source in this kernel configuration.'
fi
echo 'Offline kernel prerequisites only. Boot, ROM and session readiness remain untested.'
