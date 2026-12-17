#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Recover only the tagged PID 1 markers. Do not copy a device console log.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 3 && ( $1 == --archive || $1 == --journal || $1 == --fedora ) ]] || {
    echo "Usage: $0 --archive TAG_FILE CONSOLE_FILE | --journal TAG_FILE SYSTEM_JOURNAL | --fedora TAG_FILE SSH_HELPER" >&2
    exit 2
}
tag=$(<"$2")
[[ $tag =~ ^[a-f0-9]{16}$ ]]
source_path=$(realpath -e "$3")
# The exact same filter runs locally or on the tablet. Reject mixed boots,
# duplicate markers, truncated records and arbitrary text after an event.
filter=$(cat <<'FILTER'
set -Eeuo pipefail
export LC_ALL=C
read_console(){
    if [[ $# == 2 && $1 == --archive ]];then
        [[ -f $2 && ! -L $2 && -r $2 && $(stat -c%s "$2") -le 2097152 ]] || return 1
        cat -- "$2"
        return
    fi
    local selector=--boot=0
    if [[ $# == 2 && $1 == --journal ]];then selector=--file="$2";fi
    # The on-disk archive can be root-only. Read only systemd-pstore's
    # console field for this boot. No elevation and no previous-boot fallback.
    journalctl "$selector" --quiet --no-pager --all --output=cat --output-fields=FILE \
        _COMM=systemd-pstore _SYSTEMD_UNIT=systemd-pstore.service \
        --grep='^PStore console-ramoops-0 '
}
if [[ $# == 1 ]];then
    tr '\0' '\n' </proc/device-tree/compatible |grep -Fxq xiaomi,uke
    tr '\0' '\n' </proc/device-tree/compatible |grep -Fxq qcom,sm7675
    [[ $(uname -r) == *-unstable && $(findmnt -n -o FSTYPE /) == ext4 ]]
fi
read_console "${@:2}" |awk -v expected="UKE_RAM_$1" '
    { bytes+=length($0)+1; if (bytes>2097154) {bad=1;exit} }
    /UKE_RAM_/ {
        sub(/\r$/, "")
        if ($0 !~ /^\[ *[0-9]+\.[0-9]+\] UKE_RAM_[a-f0-9]+ [A-Z_]+$/ || $(NF-1)!=expected) bad=1
        if (++n==1 && $NF!="START") bad=1
        if (n==2) result=$NF
        if (n==3 && $NF!="RESTART") bad=1
    }
    END {
        if (bad || n!=3 || result !~ /^(QTEE_VERSION_OK|NO_TEE|WRONG_BOARD|WRONG_PROVIDER|TIMEOUT|FAILED)$/) exit 1
        print result
    }'
FILTER
)
if [[ $1 != --fedora ]];then
    result=$(bash -s -- "$tag" "$1" "$source_path" <<<"$filter")
else
    # tag is restricted to lowercase hex above. Never transmit the local path.
    result=$(timeout 20 bash "$source_path" "bash -s -- $tag" <<<"$filter")
fi
case $result in
    QTEE_VERSION_OK|NO_TEE|WRONG_BOARD|WRONG_PROVIDER|TIMEOUT|FAILED)
        printf 'Captured RAM startup result %s and restart request\n' "$result";;
    *) exit 1;;
esac
