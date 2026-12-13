#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
export LC_ALL=C

if [[ $# != 5 || ! $1 =~ ^(configure|check)$ || -z $2 || -z $3 || -z $4 ]]; then
    printf 'Usage: %s {configure|check} KERNEL_SRC FEDORA_CONFIG OUTPUT_DIR LLVM\n' "$0" >&2
    exit 64
fi

mode=$1
source_tree=$(realpath -e -- "$2")
baseline=$(realpath -e -- "$3")
output=$(realpath -m -- "$4")
llvm=$5
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
fragment=$root/kernel/configs/profiles/googlebookos.config

if [[ ! -f $source_tree/arch/arm64/Kconfig || ! -s $baseline || ! -s $fragment ]] ||
    ! grep -Fxq 'CONFIG_ARM64=y' "$baseline"; then
    printf 'Provide an ARM64 kernel tree and its resolved Senemos configuration.\n' >&2
    exit 64
fi
if [[ $output == "$source_tree" || $baseline -ef $output/.config ]]; then
    printf 'Use a dedicated Kbuild output directory for GooglebookOS.\n' >&2
    exit 64
fi

binder_kconfig=$source_tree/drivers/android/Kconfig
binder_requires_rust=false
if grep -Eq '^config ANDROID_BINDER_IPC[[:space:]]*$' "$binder_kconfig"; then
    binder_settings=(CONFIG_ANDROID_BINDER_IPC=y CONFIG_ANDROID_BINDERFS=y)
elif grep -Eq '^config ANDROID_BINDER_IPC_RUST[[:space:]]*$' "$binder_kconfig"; then
    # Rust Binder includes BinderFS. Keep module versions with full DWARF.
    binder_requires_rust=true
    binder_settings=(CONFIG_RUST=y CONFIG_ANDROID_BINDER_IPC_RUST=y
        CONFIG_EXTENDED_MODVERSIONS=y CONFIG_GENDWARFKSYMS=y CONFIG_DEBUG_INFO_DWARF5=y
        '# CONFIG_DEBUG_INFO_REDUCED is not set' '# CONFIG_DEBUG_INFO_SPLIT is not set'
        CONFIG_LTO_NONE=y)
else
    printf 'The kernel tree has no supported Android Binder driver.\n' >&2
    exit 1
fi

profile_settings() {
    cat "$fragment"
    printf '%s\n' "${binder_settings[@]}"
}

if [[ $mode == configure ]]; then
    mkdir -p -- "$(dirname -- "$output")"
    mkdir -- "$output"
    trap 'rm -rf -- "$output"' EXIT

    profile_settings > "$output/.googlebookos-profile.config"
    env KCONFIG_CONFIG="$output/.config" \
        bash "$source_tree/scripts/kconfig/merge_config.sh" -m -O "$output" \
        "$baseline" "$output/.googlebookos-profile.config"
    if [[ $binder_requires_rust == true ]]; then
        make -s -C "$source_tree" O="$output" ARCH=arm64 LLVM="$llvm" rustavailable
    fi
    make -s -C "$source_tree" O="$output" ARCH=arm64 LLVM="$llvm" LOCALVERSION= \
        KCONFIG_CONFIG="$output/.config" olddefconfig
fi
[[ -s $output/.config && ! -L $output/.config ]]

# Kconfig can silently discard values if a dependency or symbol changes.
missing=0
while IFS= read -r setting; do
    case "$setting" in
        CONFIG_*=*)
            if ! grep -Fxq -- "$setting" "$output/.config"; then
                printf 'Unresolved GooglebookOS setting: %s\n' "$setting" >&2
                missing=1
            fi
            ;;
        '# CONFIG_'*' is not set')
            symbol=${setting#\# }
            symbol=${symbol% is not set}
            if grep -q "^$symbol=" "$output/.config"; then
                printf 'Expected disabled GooglebookOS setting: %s\n' "$symbol" >&2
                missing=1
            fi
            ;;
    esac
done < <(profile_settings)
# Retain the board's hardware providers in the new configuration.
providers='^CONFIG_(ARM64|QCOM_UKE_ABL_DT|SCSI_UFS_CRYPTO|QCOM_INLINE_CRYPTO_ENGINE|QCOM_QSEECOM|QCOMTEE|KVM|DRM_MSM|DRM_MSM_DPU|DRM_PANEL_XIAOMI_O82|SND_SOC_FS19XX|SND_SOC_UKE)='
while IFS= read -r setting; do
    if ! grep -Fxq -- "$setting" "$output/.config"; then
        printf 'Baseline hardware setting changed: %s\n' "$setting" >&2
        missing=1
    fi
done < <(grep -E "$providers" "$baseline")
(( missing == 0 ))

trap - EXIT
printf 'GooglebookOS configuration verified at %s/.config\n' "$output"
