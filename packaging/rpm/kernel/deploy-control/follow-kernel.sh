#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
umask 077
here=$(dirname "$(realpath -e "$0")")
coordination=$(realpath -e "$2")
cd "$1"
exec 8>>monitor.lock
flock -n 8
id=$(<build-id)
[[ $id =~ ^[1-9][0-9]{6,9}$ && ! -e deploy ]]
sha256sum --strict --check srpm.sha256
read -r pin srpm <srpm.sha256
[[ $pin =~ ^[0-9a-f]{64}$ && $srpm == /* ]]
version=$(rpm -qp --qf '%{VERSION}-%{RELEASE}' "$srpm")
while :; do
    date -Is -d '+5 minutes' >next-build-check
    sleep 300
    curl -qfsSL --proto '=https' --max-time 30 --max-filesize 2000000 \
        "https://copr.fedorainfracloud.org/api_3/build/$id" >status.json || continue
    jq -ce --argjson id "$id" '
        select(.id==$id and .ownername=="mcc45tr" and .projectname=="uke-linux-dev")
        | {id,state,started_on,ended_on}' status.json | tee -a observations.jsonl
    case $(jq -er .state status.json) in
        succeeded) break ;;
        failed|skipped|canceled) exit 1 ;;
    esac
done
jq -e --arg v "${version%.fc46}" '.source_package.name=="senemos-uke-linux-kernel-mainline-dev"
    and .source_package.version==$v' status.json >/dev/null
sha256sum --strict --check srpm.sha256
[[ $(sha256sum <"$srpm" | cut -d" " -f1) == "$pin" ]]
"$here/submit-after.sh" "$id" "$srpm" deploy
printf '\n- %s. %s COPR %s succeeded, deploy-control COPR %s pending. No device operations.\n' \
    "$(date -Is)" "$version" "$id" "$(<deploy/build-id)" >>"$coordination"
