#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail
umask 077
reader=$(dirname "$(realpath -e "$0")")/android17-penguin-ram-log.sh
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
tag=0123456789abcdef
echo "$tag" >tag
check(){
    local status=$1
    printf '%s\n' 'unrelated line' "[    1.123456] UKE_RAM_$tag START" \
        "[    2.123456] UKE_RAM_$tag $status" "[    3.123456] UKE_RAM_$tag RESTART" >console
    [[ $(bash "$reader" --archive tag console) == "Captured RAM startup result $status and restart request" ]]
}
refuse(){
    if bash "$reader" --archive tag "$1" >output 2>&1;then echo "Unexpected acceptance of $1" >&2;exit 1;fi
    [[ ! -s output ]]
}
for status in NO_TEE WRONG_BOARD WRONG_PROVIDER FAILED TIMEOUT QTEE_VERSION_OK;do check "$status";done
sed 's/0123456789abcdef/fedcba9876543210/' console >stale
sed 's/QTEE_VERSION_OK/LOST/' console >unknown
sed 's/QTEE_VERSION_OK/QTEE_VERSION_OK trailing/' console >trailing
sed '/RESTART/d' console >incomplete
sed 's/RESTART/START/' console >order
cat console console >duplicate
cat stale console >mixed
truncate -s 2097153 oversized
for invalid in stale unknown trailing incomplete order duplicate mixed oversized;do refuse "$invalid";done
echo 'PASS all six outcomes and eight invalid RAM console cases'

# Replay only the route parser. No QEMU, devices or journal access.
# shellcheck disable=SC1091
source "${reader%/*}/android17-penguin-guest-lib.sh"
cat >route <<'ROUTE'
uke-shared-boot
uke-boot-selector
uke-boot-selector
uke-android-first-stage
uke-boot-selector
uke-hwkm-root
uke-root-guard
ROUTE
check_route route
for change in '1d' '2d' '4d' '5d' '7d' '4p' '5p' '7p' '2iuke-root-guard' '4iuke-android-first-stage' '4iuke-boot-selector';do
    sed "$change" route >bad-route
    if check_route bad-route;then echo "Unexpected route acceptance for $change" >&2;exit 1;fi
done
echo 'PASS Fedora fallback sequence and rejection of missing, early or repeated steps'

# Mock only the offline journal reader. Embedded NULs must survive the
# comparison and no part of a private console may appear in diagnostics.
printf 'private\0console\n' >archive
printf 'fixture\n' >journal
journalctl(){
    [[ $1 == --file=journal && $5 == _TRANSPORT=journal && $6 == _UID=0 && $7 == _GID=0 &&
       $8 == '--grep=^PStore console-ramoops-0 ' ]] || return 1
    case ${!#} in
        --output-fields=_UID) cat entries;;
        --output-fields=FILE) cat field; [[ $mode != error ]];;
        *) return 1;;
    esac
}
for mode in identical missing duplicate altered truncated error;do
    echo '{}' >entries
    { cat archive;printf '\n'; } >field
    case $mode in
        missing) : >entries;;
        duplicate) echo '{}' >>entries;;
        altered) printf X |dd of=field bs=1 seek=9 conv=notrunc status=none;;
        truncated) truncate -s -1 field;;
    esac
    result=different
    if guest_archive_matches_field journal archive >output 2>&1;then result=identical;fi
    [[ ! -s output ]]
    if [[ $mode == identical ]];then [[ $result == identical ]];else [[ $result == different ]];fi
done
echo 'PASS offline journal archive comparison, binary data and reader failures'
