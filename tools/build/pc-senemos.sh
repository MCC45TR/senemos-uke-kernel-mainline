#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Keep the usual edit/build cycle independent of the production worker.
set -Eeuo pipefail
export LC_ALL=C
umask 077
parent=$(realpath -e -- "$1")
shift
here=$(dirname "$(realpath -e "$0")")
prepared=$parent
if [[ -e $parent/pc-development || -L $parent/pc-development ]]; then
    prepared=$parent/pc-development
fi
source_tree=${SENEMOS_SOURCE:-$prepared/linux-7.3.9-uke}
seed=${SENEMOS_CONFIG:-$prepared/local-seed.config}
usage() {
    cat <<'HELP'
Usage: ./senemos-derle.sh [MODE]
  (default) | --development  build ARM64 Image, Uke DTB, modules and two signed local RPMs
  --rpm-only | --image-only  repackage the last build or build without RPMs
  --status                    show full build and development revision separately

Optional full builds and tests:
  --production [SRPM SHA256]   full offline build, signed RPMs and two boot tests
  --prepare-source [SRPM SHA256]     prime the verified production prep cache only
  --check-production [SRPM SHA256]   verify source and build environment only
  --verify-production [SRPM SHA256]  verify the last full output and boot tests
  --test-candidate TREE RPMDB SRPM SHA256 CORE_SHA256
                              verify one signed local build, DNF plans and ARM64 tests
  --test-transaction RPMDB    test local RPMs on disposable offline databases
  --test-storage-arm64 CORE_SHA256
                              test ext4 fscrypt and LUKS2 on a disposable ARM64 guest disk
  --test-drivers-arm64 CORE_SHA256
                              add DMA, zram, network, USB, audio and HID tests to the guest
  --test-sleep-arm64 CORE_SHA256
                              check two PL031 alarm wakes with live compressed pages
  --test-abl TREE CONFIG BASE_DT BOARD_DTBO CAPTURE RELEASE [--baseline-38]
                              compare the prepared ABL and SKU transforms with a boot capture
  --test-abl-set TREE CONFIG CAPTURE RELEASE ROM_DIR...
                              check every pinned Uke firmware pair against one capture
  --test-oss-arm64 TREE ASSETS  replay OSS driver tests on the host and ARM64 QEMU
  --test-oss-arm64 TREE SRPM SHA256 [--extended]
                              replay the OSS layer, optionally with Wi-Fi, FastRPC and audio
  --prepare-production        restore the worker from the verified local RPM cache

The default uses the prepared tree and config (SENEMOS_SOURCE, SENEMOS_CONFIG)
with up to 32 parallel jobs (JOBS=1..32). Output: senemos-son/rpms/.
No boot images, VM tests or production checks on the default path.
No upload, host trust change or staging.
HELP
}
mode=--development
if (( $# ));then mode=$1;shift;fi
case $mode in
    --help|-h) usage;exit 0 ;;
    --test-abl) exec bash "$here/pc-abl-replay.sh" "$@" ;;
    --test-abl-set) exec bash "$here/pc-abl-set.sh" "$@" ;;
    --development|--image-only|--rpm-only)
        (( $# == 0 )) || { usage >&2; exit 2; }
        args=()
        if [[ $mode != --development ]];then args+=("$mode");fi
        exec "$here/pc-arm64.sh" "$source_tree" "$seed" "$parent" "${args[@]}" ;;
    --production|--prepare-source|--prepare-production|--check-production|--verify-production|--test-candidate|--test-transaction|--test-oss-arm64|--test-storage-arm64|--test-drivers-arm64|--test-sleep-arm64|--status) ;;
    *) usage >&2;exit 2 ;;
esac
settings=$parent/pc-production.env
[[ -O $settings && -f $settings && ! -L $settings && $(stat -c %a "$settings") == 600 ]]
# shellcheck disable=SC1090
source "$settings"
if [[ $mode == --test-oss-arm64 ]];then
    [[ $# == 2 || $# == 3 || ( $# == 4 && $4 == --extended ) ]] || { usage >&2; exit 2; }
    exec bash "$here/pc-oss-arm64.sh" "$@"
fi
state=$parent/.senemos-arm64
if [[ $mode == --test-storage-arm64 || $mode == --test-drivers-arm64 || $mode == --test-sleep-arm64 ]];then
    [[ $# == 1 && $1 =~ ^[0-9a-f]{64}$ ]] || { usage >&2; exit 2; }
    exec bash "$here/pc-storage-arm64.sh" "$state" "$1" "$mode"
fi
if mkdir -m700 -- "$state" 2>/dev/null; then printf "%s\n" senemos-private-arm64-v1 >"$state/.owner"; fi
[[ -O $state && ! -L $state && -d $state && $(stat -c %a "$state") == 700 && -O $state/.owner && ! -L $state/.owner && $(<"$state/.owner") == senemos-private-arm64-v1 ]]
if [[ $mode == --status ]]; then
    (( $# == 0 )) || exit 2
    echo 'Default: development (Image, Uke DTB, modules and two local RPMs)'
    printf 'Development source: %s\nDevelopment config: %s\n' "$source_tree" "$seed"
    printf 'Development output directory: %s\n' "$state/latest"
    printf 'Production input: %s\n' "${SRPM##*/}"
    printf 'Default source SHA-256: %s\n' "$SRPM_SHA256"
    snapshot=${XDG_CACHE_HOME:-$HOME/.cache}/uke-build/production-prep-v1/snapshot
    if [[ ${SENEMOS_PREP_CACHE:-1} != 1 ]]; then
        echo "Production prep cache: disabled"
    elif [[ -f $snapshot && -O $snapshot && ! -L $snapshot && -s ${snapshot%/*}/receipt ]]; then
        printf "Production prep cache: %s bytes (checked at build time)\n" "$(stat -c %s "$snapshot")"
    else
        echo "Production prep cache: empty"
    fi
    printf "Full output directory: %s\n" "$state/production"
    if [[ -s $state/production/kernel.release ]];then
        printf 'Last full output: %s\n' "$(<"$state/production/kernel.release")"
        receipt=$state/production/source.sha256
        if [[ -s $receipt && -f $receipt && ! -L $receipt ]] &&
           read -r previous _ <"$receipt" && [[ $previous =~ ^[a-f0-9]{64}$ ]];then
            printf 'Last full source SHA-256: %s\n' "$previous"
            if [[ $previous == "$SRPM_SHA256" ]];then
                echo 'Last full source matches the default digest'
            else
                echo 'Last full source differs from the default digest'
            fi
        else
            echo 'Last full source digest unavailable'
        fi
    else echo 'Last full output: none';fi
    exec 8<"$state"
    if ! flock -sn 8;then
        echo 'Build or verification active'
        for record in "$state"/full.????????/.operation;do
            [[ -f $record && -O $record && ! -L $record && ! -L ${record%/*} ]] || continue
            # The owner can finish and remove the file during this check.
            if ! { exec 7<"$record"; } 2>/dev/null;then continue;fi
            if flock -sn 7;then exec 7<&-;continue;fi
            read -r operation requested <&7 || continue
            case $operation in
                --production|--prepare-source|--verify-production|--check-production|--test-candidate) ;;
                *) continue ;;
            esac
            [[ $requested =~ ^[0-9a-f]{64}$ ]] || continue
            printf 'Active operation: %s\nActive source SHA-256 (requested): %s\n' "$operation" "$requested"
            break
        done
        exit 0
    fi
    exec 8<&-
    echo 'Development RPMs'
    exec "$here/pc-arm64.sh" - - "$parent" --status
fi
if [[ $mode == --test-transaction ]];then
    (( $# == 1 )) || { usage >&2;exit 2; }
    exec env -u LD_LIBRARY_PATH bash "$here/pc-transaction.sh" "$state" "$1"
fi
if [[ $mode == --prepare-production ]];then
    (( $# == 0 )) || exit 2
    exec 9<"$state";flock -n 9 || exit 1
    # Reserve space only for absent reusable outputs. Existing files stay intact.
    growth=0
    [[ -d $SENEMOS_ARM64_ROOT ]] || growth=$((growth+2560*1024))
    [[ -d $SENEMOS_HOST_SDK/../test-guest ]] || growth=$((growth+16*1024))
    bash "$here/pc-cache.sh" before "$growth"
    trap 'bash "$here/pc-cache.sh" after' EXIT
    env -u LD_LIBRARY_PATH bash "$here/pc-root.sh" "$SENEMOS_ROOT_INPUTS"
    bash "$here/pc-fixture-kernel.sh" "$parent/linux-7.3.8-uke"
    exit 0
fi
if [[ -n ${SENEMOS_SOURCE:-}${SENEMOS_CONFIG:-} ]];then
    echo 'Use a cumulative SRPM for production. Unset prepared-tree overrides.' >&2
    exit 2
fi
if [[ $mode == --test-candidate ]];then
    [[ $# == 5 && $4 =~ ^[0-9a-f]{64}$ && $5 =~ ^[0-9a-f]{64}$ ]] || { usage >&2;exit 2; }
    exec bash "$here/pc-production.sh" "$parent" "$3" "$4" "$mode" "$1" "$2" "$5"
fi
if (( $# == 0 ));then set -- "$SRPM" "$SRPM_SHA256";fi
(( $# == 2 )) || { usage >&2; exit 2; }
[[ $2 =~ ^[a-f0-9]{64}$ ]] || { echo 'Supply the independent SHA-256 digest.' >&2;exit 2; }
exec "$here/pc-production.sh" "$parent" "$1" "$2" "$mode"
