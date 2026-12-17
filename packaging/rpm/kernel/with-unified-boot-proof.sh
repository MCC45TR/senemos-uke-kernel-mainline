#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Add a packaging proof before the inherited final Linux Image link.
set -Eeuo pipefail
export LC_ALL=C
[[ $# -ge 2 ]]
repo=$(cd -- "$(dirname -- "$0")/../../.." && pwd)
builder=$(realpath -e -- "$1")
shift
tree=$(realpath -e -- "$1")
source_command=
if [[ ${2:-} == --with-applied-source ]]; then
    [[ $# -ge 3 ]] || {
        echo "Usage: ${0##*/} BUILDER TREE --with-applied-source COMMAND [ARGS...]" >&2
        exit 2
    }
    source_command=$(realpath -e -- "$3")
    [[ -f $source_command && -x $source_command ]]
fi
checker=$(realpath -e -- "$tree/native-profile/packaging/native/check-migration-boot-config731.sh")
default_key=$repo/kernel/patches/dm/android-default-key-737.patch
pid1_pivot_root=$repo/kernel/patches/fs/0001-fs-move-userspace-init-fs-on-pivot-root.patch
pid1_shared_fs=$repo/kernel/patches/fs/0002-fs-preserve-pid1-shared-filesystem-state.patch
if [[ -n $source_command ]]; then
    scratch=$(mktemp -d)
else
    scratch=$(mktemp -d "$(dirname -- "$builder")/.uke-proof-hook.XXXXXXXX")
fi
trap 'find "$scratch" -depth -delete' EXIT

compile='make -C "$kernel" O="$out" "${release_args[@]}" -j"$jobs" Image modules qcom/sm7675-xiaomi-uke.dtb'
device_mapper='bash "$UKE_UNIFIED_PROOF_ASSETS/boot/image/prepare-android-device-mapper.sh" "$kernel" "$out" "${release_args[@]}"'
link='make -C "$kernel" O="$out" "${release_args[@]}" -j"$jobs" Image'
proof='bash "$UKE_UNIFIED_PROOF_ASSETS/boot/image/build-unified-proof.sh" "$kernel" "$out" "$init" "$source_modules" "$release" "$jobs"'
selector="$tree/arch/arm64/kernel/uke-root-selector.h"
shared_selector=
if [[ -v UKE_SHARED_ANDROID_BUILD_SOURCE ]]; then
    shared_selector='install -m644 "$here/uke-root-selector.h" "$kernel/arch/arm64/kernel/uke-root-selector.h"'
    printf '%s  %s\n' c9d89868ba59eb70d042bbb3f70f8c036a3b45004e9f82c2a2accd1bb7cde94d "$selector" |
        sha256sum -c --strict --quiet -
    cp -p -- "$selector" "$scratch/parent-selector.h"
fi
awk -v compile="$compile" -v device_mapper="$device_mapper" -v link="$link" -v proof="$proof" \
    -v shared_selector="$shared_selector" '
    $0 == compile {print device_mapper; compiled++}
    $0 == "if [[ $shared_source == true ]]; then" && !shared && shared_selector != "" {
        print proof
        shared++
    }
    $0 == link {
        if (shared_selector == "") print proof
        else print shared_selector
        linked++
    }
    {print}
    END {if (compiled != 1 || linked != 1 || (shared_selector != "" && shared != 1)) exit 1}
' "$builder" > "$scratch/build-payload.sh"
# Keep the inherited config comparisons exact without replacing the compiled config.
awk '
    $1 == "bash" && $2 == "\"$kernel/native-generated/dm-verity/project-config.sh\"" {
        print "bash \"$UKE_UNIFIED_PROOF_ASSETS/boot/image/prepare-android-device-mapper.sh\" --project \"$effective\" > \"$stage/android-device-mapper-inverse.config\""
        print "effective=\"$stage/android-device-mapper-inverse.config\""
        matched++
    }
    {print}
    END {if (matched != 1) exit 1}
' "$checker" > "$scratch/boot-config-check.sh"
bash -n "$scratch/build-payload.sh"
bash -n "$scratch/boot-config-check.sh"

if [[ -z $source_command ]]; then
    # Keep the original paths for relative lookups and restoration checks.
    cp -p -- "$builder" "$scratch/parent.sh"
    cp -p -- "$checker" "$scratch/parent-check.sh"
fi
applied=false
restore() {
    local status=$? failed=false
    trap - EXIT
    if [[ -z $source_command ]]; then
        if ! mv -T -- "$scratch/parent.sh" "$builder"; then failed=true; fi
        if ! mv -T -- "$scratch/parent-check.sh" "$checker"; then failed=true; fi
    fi
    if [[ -f $scratch/parent-selector.h ]] && ! mv -T -- "$scratch/parent-selector.h" "$selector"; then
        failed=true
    fi
    if [[ $applied == true ]] &&
        ! git -C "$tree" apply --reverse "$pid1_shared_fs" "$pid1_pivot_root" "$default_key"; then
        failed=true
    fi
    if [[ $failed == false ]]; then
        find "$scratch" -depth -delete
    else
        printf 'Restoration of the inherited boot inputs requires %s\n' "$scratch" >&2
        status=44
    fi
    exit "$status"
}
trap restore EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
git -C "$tree" apply --check --whitespace=error-all "$default_key" "$pid1_pivot_root" "$pid1_shared_fs"
git -C "$tree" apply --whitespace=error-all "$default_key" "$pid1_pivot_root" "$pid1_shared_fs"
applied=true
if [[ -n $source_command ]]; then
    "$source_command" "$tree" "${@:4}"
else
    chmod --reference="$builder" "$scratch/build-payload.sh"
    chmod --reference="$checker" "$scratch/boot-config-check.sh"
    mv -T -- "$scratch/boot-config-check.sh" "$checker"
    mv -T -- "$scratch/build-payload.sh" "$builder"
    UKE_UNIFIED_PROOF_ASSETS=$repo bash "$builder" "$@"
fi
