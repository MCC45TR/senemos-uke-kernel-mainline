#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Run after the common DM transform. Invert only this delta for previous config checks.
set -Eeuo pipefail
export LC_ALL=C
here=$(cd -- "$(dirname -- "$0")" && pwd)
base=$here/prepare-android-device-mapper-base.sh
fragment=$here/axion.config

project() {
    awk -v initial="${2:-}" '
        function symbol(s) {sub(/^# /,"",s);sub(/[= ].*/,"",s);return s}
        NR==FNR {key=symbol($0); if (key in wanted) exit 1; wanted[key]=$0; next}
        {
            key=symbol($0)
            if (key=="CONFIG_QUOTA_TREE") {
                if ($0!="CONFIG_QUOTA_TREE=y" || quota++) exit 1
                next
            }
            if (!(key in wanted)) {print; next}
            if ($0!=wanted[key] || seen[key]++) exit 1
            # The boot recipe resolves the new Kconfig with ashmem off before
            # device mapper. Earlier reference configurations predate the option.
            if (key=="CONFIG_ASHMEM") {
                if (initial=="prepared") print "# CONFIG_ASHMEM is not set"
                next
            }
            if (key=="CONFIG_ASHMEM_C" || key=="CONFIG_MEMFD_ASHMEM_SHIM") next
            if (key=="CONFIG_NET_IP_TUNNEL" || key=="CONFIG_CRYPTO_LIB_CHACHA") {
                print key "=m"
                next
            }
            if (key ~ /^CONFIG_(HAVE_ARCH_USERFAULTFD_(WP|MINOR)|USERFAULTFD_RWP|PTE_MARKER_UFFD_WP|NET_UDP_TUNNEL|WIREGUARD_DEBUG|CRYPTO_LIB_CURVE25519(_GENERIC)?|CRYPTO_LIB_POLY1305(_ARCH)?|CRYPTO_LIB_CHACHA20POLY1305|USB_F_MIDI)$/)
                next
            if (key=="CONFIG_UCLAMP_BUCKETS_COUNT") {
                print "CONFIG_UCLAMP_BUCKETS_COUNT=5"
                next
            }
            if (key=="CONFIG_ANDROID_BINDER_DEVICES") {
                print "CONFIG_ANDROID_BINDER_DEVICES=\"\""
                next
            }
            if (key !~ /^CONFIG_F2FS_FS_(LZO|LZORLE|LZ4|LZ4HC|ZSTD)$/ &&
                key!="CONFIG_FS_VERITY_BUILTIN_SIGNATURES")
                print "# " key " is not set"
        }
        END {
            if (quota!=1) exit 1
            for (key in wanted) if (seen[key]!=1) exit 1
        }' "$fragment" "$1"
}
verify() {
    local required
    # Guard the common IPC, security and storage interfaces after olddefconfig.
    for required in TRACEPOINTS BLK_DEV_INITRD BOOT_CONFIG DEVTMPFS EXT4_FS EXT4_FS_SECURITY \
            ANDROID_BINDER_IPC ANDROID_BINDERFS SECURITY_SELINUX SECCOMP SECCOMP_FILTER \
            NAMESPACES MEMFD_CREATE SHMEM ASHMEM ASHMEM_C MEMFD_ASHMEM_SHIM CGROUPS CGROUP_BPF BPF_SYSCALL DMA_SHARED_BUFFER \
            DMABUF_HEAPS EROFS_FS_SECURITY EROFS_FS_ZIP FUSE_PASSTHROUGH; do
        grep -Fxq "CONFIG_$required=y" "$1" || { echo "Missing $required" >&2; return 1; }
    done
    for required in QCOM_UKE_ABL_DT F2FS_FS F2FS_FS_SECURITY FS_ENCRYPTION \
            FS_ENCRYPTION_INLINE_CRYPT BLK_INLINE_ENCRYPTION SCSI_UFS_CRYPTO \
            MODULE_SIG_FORCE CRYPTO_XTS CRYPTO_CTS CRYPTO_AES QUOTA \
            PSI MEMCG LRU_GEN DAMON DAMON_PADDR UCLAMP_TASK UCLAMP_TASK_GROUP \
            CPU_FREQ_GOV_SCHEDUTIL ENERGY_MODEL ZRAM_MULTI_COMP CPU_IDLE CPU_IDLE_GOV_TEO \
            ARM_PSCI_CPUIDLE ARM_PSCI_CPUIDLE_DOMAIN QCOM_RPMH QCOM_RPMHPD QCOM_AOSS_QMP \
            PM_GENERIC_DOMAINS_SLEEP WQ_POWER_EFFICIENT_DEFAULT QCOM_SCM QCOM_TZMEM \
            QCOM_TZMEM_MODE_SHMBRIDGE TEE TEE_DMABUF_HEAPS; do
        grep -Fxq "CONFIG_$required=y" "$1" || { echo "Missing $required" >&2; return 1; }
    done
    for required in QCOM_STATS USB_LIBCOMPOSITE USB_CONFIGFS SND SND_RAWMIDI SND_SEQ_DEVICE EROFS_FS FUSE_FS DMABUF_HEAPS_SYSTEM DM_VERITY DM_SNAPSHOT DM_DEFAULT_KEY QCOMTEE QCOM_INLINE_CRYPTO_ENGINE ZRAM TCP_CONG_BBR; do
        grep -Fxq "CONFIG_$required=m" "$1" || { echo "Missing $required" >&2; return 1; }
    done
    project "$1" >/dev/null
}
if [[ $# == 2 && $1 == --verify ]]; then verify "$2"; exit; fi
if [[ $# == 2 && $1 == --project ]]; then
    # The embedded boot checker regenerates its reference *inside* the
    # overlay. The later RPM check compares the restored, original tree.
    case ${UKE_AXION_PREPARED_KCONFIG-} in
        1) phase=prepared ;;
        '') phase=historical ;;
        *) exit 2 ;;
    esac
    project "$2" "$phase" | bash "$base" --project /dev/stdin
    exit
fi
[[ $# -ge 2 ]]
tree=$(realpath -e -- "$1")
out=$(realpath -e -- "$2")
cfg=$out/.config
tmp=$(mktemp -d "$out/.axion-config.XXXXXXXX")
cp -p -- "$cfg" "$tmp/original"
cleanup() {
    local status=$?
    trap - EXIT
    if ((status)); then cp -p -- "$tmp/original" "$cfg" || exit 45; fi
    find "$tmp" -depth -delete
    exit "$status"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
bash "$base" "$@"
shift 2
if grep -Fxq CONFIG_F2FS_FS_COMPRESSION=y "$cfg"; then verify "$cfg"; exit; fi
cp -p -- "$cfg" "$tmp/dm"
options=()
while IFS= read -r setting; do
    case "$setting" in
        'CONFIG_ANDROID_BINDER_DEVICES="binder,hwbinder,vndbinder"')
            options+=(--set-str ANDROID_BINDER_DEVICES 'binder,hwbinder,vndbinder') ;;
        CONFIG_UCLAMP_BUCKETS_COUNT=20) options+=(--set-val UCLAMP_BUCKETS_COUNT 20) ;;
        CONFIG_USB_F_MIDI=m) options+=(--module USB_F_MIDI) ;;
        '# CONFIG_WIREGUARD_DEBUG is not set') options+=(--disable WIREGUARD_DEBUG) ;;
        CONFIG_*=y) name=${setting#CONFIG_}; options+=(--enable "${name%=y}") ;;
        '# CONFIG_F2FS_FS_LZ4HC is not set') options+=(--disable F2FS_FS_LZ4HC) ;;
        *) exit 2 ;;
    esac
done < "$fragment"
bash "$tree/scripts/config" --file "$cfg" "${options[@]}"
make -C "$tree" O="$out" "$@" olddefconfig
verify "$cfg"
project "$cfg" prepared > "$tmp/prior"
cmp -- "$tmp/dm" "$tmp/prior"
