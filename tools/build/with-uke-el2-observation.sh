#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail

if [[ $# -lt 6 ]]; then
    echo 'Usage: with-uke-el2-observation.sh PROFILE KERNEL OUTPUT INITRAMFS_BASE ABI JOBS [PRODUCER_ARGS...]' >&2
    exit 64
fi
profile=$1
shift
tree=$(realpath -e "$1")
out=$(realpath -m "$2")
release=$4
here=$(cd -- "$(dirname -- "$0")" && pwd -P)
patch_dir="$here/../../kernel/patches/boot/uke-el2-observation"
case $profile in
    no-call|no-call-diskless)
        patch="$patch_dir/0001-arm64-record-uke-cpu-entry.patch"
        flag=ARM64_UKE_EL_ENTRY_TRACE
        expected_marker='UKE_EL_ENTRY version=1'
        excluded_marker='UKE_EL2_QUERY:'
        ;;
    query-only|query-only-diskless)
        patch="$patch_dir/0002-qcom-scm-observe-uke-el2-advertisement.patch"
        flag=QCOM_SCM_UKE_EL2_QUERY
        expected_marker='UKE_EL2_QUERY:'
        excluded_marker='UKE_EL_ENTRY version=1'
        ;;
    *) echo 'Unknown Uke EL2 observation profile' >&2; exit 64 ;;
esac
if [[ ! $release =~ ^7\.3\.6-[1-9][0-9]*-kvm$ || $tree == "$out" ]]; then
    echo 'The observation build requires an isolated Linux 7.3.6 KVM-profile ABI' >&2
    exit 64
fi
if [[ $profile == *-diskless || $release == 7.3.6-310[34]-kvm ]]; then
    case "$profile:$release" in
        no-call-diskless:7.3.6-3103-kvm|query-only-diskless:7.3.6-3104-kvm) ;;
        *) exit 64 ;;
    esac
fi

producer="$tree/boot-recipe/src/boot/build-payload.sh"
test -f "$producer" && test ! -L "$producer"
staged=$(mktemp "$(dirname "$producer")/.uke-el2-payload.XXXXXXXX")
trap 'rm -f -- "$staged"' EXIT

# This is the final Image link, after the inherited config comparisons.
# The generated script stays beside its original so all relative paths resolve.
awk '
    /^make -C "\$kernel" O="\$out" LOCALVERSION="\$localversion" -j"\$jobs" Image$/ {
        matches++
        print "bash \"$UKE_EL2_LINK_DRIVER\" \"$kernel\" \"$out\" \"$jobs\" LOCALVERSION=\"$localversion\""
        next
    }
    /^make -C "\$kernel" O="\$out" "\$\{release_args\[@\]\}" -j"\$jobs" Image$/ {
        matches++
        print "bash \"$UKE_EL2_LINK_DRIVER\" \"$kernel\" \"$out\" \"$jobs\" \"${release_args[@]}\""
        next
    }
    { print }
    END {
        if (matches != 1) {
            print "Expected one final boot Image link, found " (matches + 0) > "/dev/stderr"
            exit 65
        }
    }
' "$producer" > "$staged"
bash -n "$staged"

export UKE_EL2_LINK_DRIVER="$here/uke-el2-observation-link.sh"
export UKE_EL2_PROFILE="$profile"
export UKE_EL2_PATCH="$patch" UKE_EL2_FLAG="$flag"
export UKE_EL2_EXPECTED_MARKER="$expected_marker" UKE_EL2_EXCLUDED_MARKER="$excluded_marker"
export SENEMOS_PUBLICATION_ABI="$release"
bash "$staged" "$@"
