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
