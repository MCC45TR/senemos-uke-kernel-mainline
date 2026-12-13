#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Check the unified boot artifact within the cumulative unstable build.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 4 || $# == 5 ]] || {
    echo "Usage: ${0##*/} PARENT_SPEC PROOF_SOURCE_TAR ALLOCATED_RELEASE NEW_SPEC [AXION_INPUT_SOURCE_TAR]" >&2
    exit 2
}
parent=$(realpath -e -- "$1")
assets=$(realpath -e -- "$2")
next=$3
output=$(realpath -m -- "$4")
[[ ${assets##*/} == uke-unified-boot-proof.tar.xz && $next =~ ^[1-9][0-9]{0,5}$ ]]
[[ ! -e $output && ! -L $output ]]
current=$(sed -nE 's/^%global normal_rpm_release ([1-9][0-9]{0,5})$/\1/p' "$parent")
[[ $current =~ ^[1-9][0-9]{0,5}$ && $((current + 1)) == "$next" ]]
grep -Fxq 'Name: senemos-uke-linux-kernel-mainline-unstable' "$parent"
version=$(sed -nE 's/^Version: ([0-9]+\.[0-9]+\.[0-9]+)$/\1/p' "$parent")
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]
last=$(sed -nE 's/^Source([0-9]+): .*/\1/p' "$parent" | sort -n | tail -n1)
[[ $last =~ ^[0-9]+$ ]]
sha=$(sha256sum < "$assets")
day=$(date '+%a %b %d %Y')
profile=fixture
axion_sha=
if [[ $# == 5 ]]; then
    axion=$(realpath -e -- "$5")
    [[ ${axion##*/} == uke-unified-axion-inputs.tar.xz ]]
    [[ $(tar -tJf "$axion" | sort) == $'fstab.qcom\ninit_boot.img' ]]
    root=$(cd -- "$(dirname -- "$0")/../../.." && pwd)
    profile=$(jq -er '.profile_id' "$root/boot/initramfs/android/axion-uke-20261123.json")
    axion_sha=$(sha256sum < "$axion")
fi

tmp=$(mktemp "${output}.XXXXXXXX")
trap 'rm -f -- "$tmp"' EXIT
awk -v revision="$next" -v last="$last" -v version="$version" -v day="$day" -v sha="${sha%% *}" \
    -v profile="$profile" -v axion_sha="${axion_sha%% *}" '
    /^%global normal_rpm_release / {
        print "%global normal_rpm_release " revision
        releases++
        next
    }
    $0 ~ ("^Source" last ": ") {
        print
        print "Source" (last + 1) ": uke-unified-boot-proof.tar.xz"
        print "BuildRequires: patch glibc-static libstdc++-static libsodium-devel libsodium-static zlib-ng-compat-static"
        if (axion_sha) {
            print "Source" (last + 2) ": uke-unified-axion-inputs.tar.xz"
            print "BuildRequires: lz4"
        }
        sources++
        next
    }
    /^export ARCH=arm64 LLVM=1 LLVM_IAS=1$/ {
        proof = "%{SOURCE" (last + 1) "}"
        print "unified_proof_assets=$PWD/native-generated/uke-unified-boot-proof"
        print "echo " sha " " proof " | sha256sum -c --strict --quiet"
        print "mkdir -p \"$unified_proof_assets\""
        print "tar -xJf " proof " -C \"$unified_proof_assets\""
        if (axion_sha) {
            axion = "%{SOURCE" (last + 2) "}"
            print "export UKE_UNIFIED_AXION_INPUT_DIR=$PWD/native-generated/uke-unified-axion-inputs"
            print "echo " axion_sha " " axion " | sha256sum -c --strict --quiet"
            print "mkdir -p \"$UKE_UNIFIED_AXION_INPUT_DIR\""
            print "tar -xJf " axion " -C \"$UKE_UNIFIED_AXION_INPUT_DIR\""
        } else {
            print "unset UKE_UNIFIED_AXION_INPUT_DIR"
        }
        builds++
    }
    /^[ \t]+bash boot-recipe\/src\/boot\/build-payload.sh / {
        sub(/bash boot-recipe\/src\/boot\/build-payload.sh /,
            "bash \"$unified_proof_assets/packaging/rpm/kernel/with-unified-boot-proof.sh\" boot-recipe/src/boot/build-payload.sh ")
        hooks++
    }
    /^bash "\$verity_assets\/project-config\.sh" "\$runtime_736_assets\/pmsg-legacy\.config" > "\$verity_assets\/legacy\.config"$/ {
        print "android_storage_legacy=\"$runtime_736_assets/pmsg-legacy.config\""
        print "if grep -Fxq '\''CONFIG_DM_DEFAULT_KEY=m'\'' \"$android_storage_legacy\"; then"
        print "    bash \"$unified_proof_assets/boot/image/prepare-android-device-mapper.sh\" --project \"$android_storage_legacy\" > \"$verity_assets/android-inverse.config\""
        print "    android_storage_legacy=\"$verity_assets/android-legacy.config\""
        print "    sed '\''/^# CONFIG_DM_DEFAULT_KEY is not set$/d'\'' \"$verity_assets/android-inverse.config\" > \"$android_storage_legacy\""
        print "fi"
        print "bash \"$verity_assets/project-config.sh\" \"$android_storage_legacy\" > \"$verity_assets/legacy.config\""
        legacy++
        next
    }
    /^bash %{SOURCE398} %{_specdir}\/%{name}\.spec %{buildroot} %{krel} %{normal_parent_copr}$/ {
        checks++
    }
    /^%install$/ {
        print
        quote = sprintf("%c", 39)
        print "proof=%{_uke_out}/unified-boot-proof"
        print "manifest=\"$proof/unified-boot-manifest.json\""
        print "(cd \"$proof\" && sha256sum -c --strict --quiet SHA256SUMS)"
        print "cmp \"$proof/modules.sha256\" %{_uke_out}/modules.sha256"
        print "test \"$(jq -er .module_certificate_sha256 \"$manifest\")\" = \"$(sha256sum %{_uke_out}/module-signing.x509 | cut -d \" \" -f1)\""
        print "jq -ce --arg profile " profile " --arg release \"%{krel}\" " quote
        print "    select(.proof_only == true and .release_id == $release and"
        print "           .payloads[1].profile_id == $profile and .android_bootstrap.profile_id == $profile and"
        print "           (.proof_source_commit | test(\"^[a-f0-9]{40}$\")))"
        print "    | {release_id, proof_source_commit, boot_sha256:.boot.boot_sha256, kernel_sha256:.boot.kernel_sha256,"
        print "       initramfs_sha256, module_inventory_sha256, module_certificate_sha256,"
        print "       android_profile:.android_bootstrap.profile_id, usb_udc:.android_bootstrap.usb_udc}"
        print quote " \"$manifest\""
        installs++
        next
    }
    /^%changelog$/ {
        print
        print "* " day " Uke Linux <75160848+MCC45TR@users.noreply.github.com> - " version "-" revision
        print "- Verify the shared boot artifact and PID 1 handoff inputs during the build."
        print "- Build the signed Android verity, snapshot and metadata encryption targets."
        print ""
        changelogs++
        next
    }
    {print}
    END {
        if (releases != 1 || sources != 1 || builds != 1 ||
            hooks != 1 || legacy != 1 || checks != 1 || installs != 1 || changelogs != 1) exit 1
    }
' "$parent" > "$tmp"
ln -- "$tmp" "$output"
