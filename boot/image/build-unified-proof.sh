#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Run inside the cumulative boot builder while its module signing key is live.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 6 ]] || {
    echo "Usage: ${0##*/} KERNEL_TREE BUILD_OUTPUT FEDORA_ROOT MODULE_ROOT RELEASE JOBS" >&2
    exit 2
}
repo=$(cd -- "$(dirname -- "$0")/../.." && pwd)
tree=$(realpath -e -- "$1")
build=$(realpath -e -- "$2")
fedora=$(realpath -e -- "$3")
modules=$(realpath -e -- "$4")
release=$5
jobs=$6
source_commit=$(<"$repo/source-commit")
[[ $(uname -m) == aarch64 && $jobs =~ ^[1-9][0-9]*$ ]]
[[ $source_commit =~ ^[0-9a-f]{40}$ ]]
[[ $release == "$(<"$build/include/config/kernel.release")" && ! -e $build/unified-boot-proof ]]
[[ -x $build/usr/gen_init_cpio && -d $modules/kernel ]]

work=$(mktemp -d "$build/.unified-proof.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cp -- "$build/.config" "$work/legacy.config"
link_started=false
restore_config() {
    local status=$?
    trap - EXIT
    if cp -- "$work/legacy.config" "$build/.config" &&
        { [[ $link_started == false ]] || rm -f -- "$build/arch/arm64/kernel/uke-abl.o"; }; then
        find "$work" -depth -delete
    else
        printf 'The inherited Kbuild configuration is retained at %s\n' "$work/legacy.config" >&2
        status=44
    fi
    exit "$status"
}
trap restore_config EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

grep -Fxq 'CONFIG_DM_VERITY_FEC=y' "$build/.config"
grep -Fxq 'CONFIG_DM_SNAPSHOT=m' "$build/.config"
grep -Fxq 'CONFIG_DM_DEFAULT_KEY=m' "$build/.config"
zstd -qdc -- "$modules/kernel/drivers/md/dm-verity.ko.zst" > "$work/dm-verity.ko"
nm -P --defined-only "$work/dm-verity.ko" > "$work/dm-verity.symbols"
grep -Eq '^verity_fec_decode[[:space:]]+[tT][[:space:]]' "$work/dm-verity.symbols"
zstd -qdc -- "$modules/kernel/drivers/md/dm-snapshot.ko.zst" > "$work/dm-snapshot.ko"
snapshot_aliases=$(modinfo -F alias "$work/dm-snapshot.ko")
grep -Fxq 'dm-snapshot-origin' <<< "$snapshot_aliases"
grep -Fxq 'dm-snapshot-merge' <<< "$snapshot_aliases"
default_key_aliases=$(modinfo -F alias "$modules/kernel/drivers/md/dm-default-key.ko.zst")
grep -Fxq 'dm-default-key' <<< "$default_key_aliases"

compile=(-std=c++20 -O2 -Wall -Wextra -Werror -static -s -ffunction-sections -fdata-sections '-Wl,--gc-sections')
g++ "${compile[@]}" "$repo/boot/initramfs/uke-boot-dispatch.cpp" \
    "$repo/boot/initramfs/unified-payload.cpp" -lsodium -lz -o "$work/dispatcher"

initramfs=$repo/boot/initramfs
epoch=${SOURCE_DATE_EPOCH:?}
mkdir "$work/link"
(
    cd -- "$modules"
    find kernel -type f -print0 | sort -z | xargs -0 sha256sum
) > "$work/link/modules.sha256"
recovery_args=()
recovery_digest=
if [[ -v UKE_UNIFIED_FEDORA_RESCUE_INPUT_DIR || -v UKE_UNIFIED_FEDORA_RESCUE_INPUT_SHA256 ]]; then
    recovery_digest=${UKE_UNIFIED_FEDORA_RESCUE_INPUT_SHA256:?missing Fedora recovery inventory hash}
    recovery_args=(--axion-rescue "${UKE_UNIFIED_FEDORA_RESCUE_INPUT_DIR:?missing Fedora recovery input}" "$recovery_digest" "$source_commit")
fi
bash "$initramfs/dracut/unified/build-fedora-payload.sh" \
    "$fedora" "$build/usr/gen_init_cpio" "$work/fedora.cpio.gz" "$epoch" \
    "$tree" "$modules" "$work/link/modules.sha256" "$build/certs/signing_key.x509" "$release" "${recovery_args[@]}"
if [[ -n ${UKE_UNIFIED_AXION_INPUT_DIR:-} ]]; then
    grep -Fxq 'CONFIG_ZRAM=m' "$build/.config"
    grep -Fxq 'CONFIG_ZSMALLOC=y' "$build/.config"
    bash "$initramfs/android/build-axion-first-stage.sh" "$build/usr/gen_init_cpio" "$work/dispatcher" \
        "$tree" "$modules" "$work/link/modules.sha256" "$build/certs/signing_key.x509" \
        "$release" "$UKE_UNIFIED_AXION_INPUT_DIR" "$work/android"
    jq -er --arg release "$release" '
        select(.release_id == $release and (.release_id | test("^[0-9.]+-[1-9][0-9]*-unstable$"))) |
        .first_stage_module_names as $names |
        select(($names | length) > 0 and ($names | length) <= 64 and
               ($names | unique | length) == ($names | length) and
               all($names[]; test("^[A-Za-z0-9_]{1,55}$"))) |
        "#include <array>\n#include <string_view>\n" +
        "constexpr std::string_view expected_release = \(.release_id | @json);\n" +
        "constexpr std::array<std::string_view, \($names | length)> expected_modules{\n" +
        ($names | map(@json) | join(",\n")) + "\n};"
    ' "$work/android/android-ramdisk.json" > "$work/axion-boot-module-set.h"
    g++ "${compile[@]}" -I "$work" "$initramfs/android/axion-boot-modules.cpp" -o "$work/axion-boot-modules"
else
    mkdir "$work/android"
    g++ "${compile[@]}" "$repo/tests/boot-dispatch/init-fixture.cpp" -o "$work/init-fixture"
    (
        cd -- "$work"
        printf 'android\n' > target
        cat > fixture.list <<'EOF'
dir /proc 0755 0 0
file /init init-fixture 0755 0 0
file /target target 0640 1234 1235 /target-alias
EOF
        "$build/usr/gen_init_cpio" -t "$epoch" fixture.list | gzip -n -9 > android/first-stage.cpio.gz
    )
    jq -n '{profile_id:"fixture"}' > "$work/android/android-ramdisk.json"
fi
bootstrap=$(jq -er '.profile_id' "$work/android/android-ramdisk.json")
sh "$initramfs/build-unified-initramfs.sh" "$build/usr/gen_init_cpio" "$work/dispatcher" \
    "$work/fedora.cpio.gz" "$work/android/first-stage.cpio.gz" "$release" "$bootstrap" "$epoch" "$work/compose"

# The ABL header returns to its original timestamp after the variant link.
# Rebuild the ABL object during the inherited link against that header.
link_started=true
bash "$repo/kernel/patches/boot/uke-unified-bootargs-737/build-with-layer.sh" "$tree" \
    bash "$repo/boot/image/link-unified-image.sh" "$tree" "$build" "$work/compose" "$jobs"

# Use the inherited boot codec after its cumulative source layers. The
# ordinary builder compiles its own copy later for the installed package.
clang++ -std=c++20 -O2 -Wall -Wextra -Werror \
    "$tree/boot-recipe/src/boot/boot-image.cpp" -o "$work/boot-image"
ln -s -- "$build/"{arch,include,System.map} "$work/link/"
ln -s -- "$build/certs/signing_key.x509" "$work/link/module-signing.x509"
bash "$repo/boot/image/package-unified.sh" "$work/boot-image" "$tree" "$work/link" \
    "$work/compose" "$work/proof"
install -m644 "$build/.config" "$work/link/modules.sha256" "$work/proof/"
manifest=$work/proof/unified-boot-manifest.json
axion_modules_digest=
if [[ -f $work/axion-boot-modules ]]; then
    install -m0755 "$work/axion-boot-modules" "$work/proof/"
    axion_modules_digest=$(sha256sum < "$work/proof/axion-boot-modules")
fi
jq --arg source_commit "$source_commit" --arg recovery_digest "$recovery_digest" \
    --arg axion_modules_digest "${axion_modules_digest%% *}" \
    --slurpfile android "$work/android/android-ramdisk.json" '
    . + {proof_only:true, proof_source_commit:$source_commit, android_bootstrap:$android[0]} |
    if $axion_modules_digest != "" then
        .android_bootstrap += {boot_modules_helper_sha256:$axion_modules_digest,
                              native_hardware_loader:"firmware-readback-v1",
                              turnip_bind_probe:"readonly-inode-v1",
                              wireless_loader:"wpss-registration-v1"}
    else . end |
    if $recovery_digest != "" then . + {fedora_recovery: {input_inventory_sha256: $recovery_digest}} else . end
' "$manifest" > "$work/proof-manifest.json"
install -m644 "$work/proof-manifest.json" "$manifest"
(
    cd -- "$work/proof"
    files=(senemos-uke-unified.boot.img unified-boot-manifest.json .config modules.sha256)
    if [[ -f axion-boot-modules ]]; then files+=(axion-boot-modules); fi
    sha256sum "${files[@]}" > SHA256SUMS
)
mv -T --no-clobber -- "$work/proof" "$build/unified-boot-proof"
[[ ! -e $work/proof ]]
