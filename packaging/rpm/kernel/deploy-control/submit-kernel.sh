#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Called by the cumulative allocator after signing off the assembled input.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 5 && $1 =~ ^[1-9][0-9]{6,9}$ && $3 =~ ^[0-9a-f]{64}$ && ! -e $4 && ! -L $4 && -s $5 ]] ||
    { echo "Usage: $0 SUCCESSFUL_PARENT_ID SRPM SHA256 NEW_PRIVATE_RUN KERNEL_PREPARATION_FILE" >&2; exit 2; }
here=$(dirname "$(realpath -e "$0")")
parent=$1 srpm=$(realpath -e "$2") pin=$3 coordination=$(realpath -e "$5")
source=$(git -C "$here" rev-parse HEAD)
[[ -z $(git -C "$here" status --porcelain) ]]
family=senemos-uke-linux-kernel-mainline-unstable
project=mcc45tr/uke-linux-unstable
chroot=fedora-rawhide-aarch64
api=https://copr.fedorainfracloud.org/api_3
mkdir -m700 "$4"
cd "$4"
exec 9>>"$(dirname "$coordination")/copr-submit.lock"
flock -n 9
printf '%s  %s\n' "$pin" "$srpm" >srpm.sha256
sha256sum --strict --check srpm.sha256
rpm2cpio "$srpm" | cpio --quiet -i --to-stdout "./$family.spec" >kernel.spec
git apply --no-index --reverse --check "$here/split.patch"
fetch=(curl -qfsSL --proto '=https' --max-time 30 --max-filesize 2000000)
"${fetch[@]}" "$api/build/list?ownername=mcc45tr&projectname=uke-linux-unstable&packagename=$family&limit=100" >queue.json
prior=$(jq -er --arg family "$family" --argjson parent "$parent" '
    select(all(.items[]; .source_package.name==$family and
        (.state=="failed" or .state=="canceled" or .state=="skipped" or .state=="succeeded")))
    | [.items[]|select(.state=="succeeded")] | max_by(.id)
    | select(.id==$parent) | .source_package.version' queue.json)
[[ $prior =~ ^7[.]3[.]8-([1-9][0-9]*)$ ]]
version=7.3.8-$((BASH_REMATCH[1]+1))
[[ ${srpm##*/} == "$family-$version.fc46.src.rpm" ]]
[[ $(rpm -qp --qf '%{NAME}-%{VERSION}-%{RELEASE}:%{SOURCEPACKAGE}' "$srpm") == "$family-$version.fc46:1" ]]
rpmspec --target aarch64 --define 'dist .fc46' -P kernel.spec >expanded
[[ $(grep -Fxc "Requires: $family-deploy-control = $version.fc46" expanded) == 2 ]]
date -Is >submission-started
copr-cli build --nowait --timeout 1200 -r "$chroot" "$project" "$srpm" 2>&1 | tee submission.log
sed -n 's/^Created builds: \([0-9]*\)$/\1/p' submission.log >build-id
id=$(<build-id)
[[ $id =~ ^[1-9][0-9]{6,9}$ ]]
printf '\n- %s. %s-unstable COPR %s from %s, source %s, SRPM %s. Split deployment pending. No device transaction by this job. %s\n' \
    "$(date -Is)" "$version" "$id" "$parent" "$source" "$pin" "$PWD" >>"$coordination"
flock -u 9
exec "$here/follow-kernel.sh" "$PWD" "$coordination"
