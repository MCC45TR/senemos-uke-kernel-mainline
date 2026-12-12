#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Submit the independent validator only for a successful cumulative kernel.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 3 && $1 =~ ^[1-9][0-9]{6,9}$ && ! -e $3 && ! -L $3 ]] ||
    { echo "Usage: $0 KERNEL_BUILD_ID SUBMITTED_SRPM NEW_PRIVATE_DIRECTORY" >&2; exit 2; }
id=$1 srpm=$(realpath -e "$2")
here=$(dirname "$(realpath -e "$0")")
mkdir -m700 -- "$3"
cd -- "$3"
family=senemos-uke-linux-kernel-mainline-unstable
project=mcc45tr/uke-linux-unstable
api=https://copr.fedorainfracloud.org/api_3
fetch=(curl -qfsSL --proto '=https' --max-time 45 --max-filesize 1500000)
"$here/prepare-worker.sh" "$id" "$srpm" worker
sha256sum worker "$srpm" >inputs.sha256
version=$(rpm -qp --qf '%{VERSION}-%{RELEASE}' "$srpm")
version=${version%.fc46}
"${fetch[@]}" "$api/build/$id" >kernel.json
jq -e --argjson id "$id" --arg family "$family" --arg version "$version" '
    .id==$id and .ownername=="mcc45tr" and .projectname=="uke-linux-unstable" and .state=="succeeded"
    and .source_package.name==$family and .source_package.version==$version
' kernel.json >/dev/null
"${fetch[@]}" "$api/build/list?ownername=mcc45tr&projectname=uke-linux-unstable&packagename=$family-deploy-control&limit=100" >queue.json
jq -e --arg v "$version" '(.items|type)=="array" and all(.items[];
   .state=="failed" or .state=="canceled" or .state=="skipped" or
   (.state=="succeeded" and .source_package.version!=$v))' queue.json >/dev/null
deps="bash coreutils curl jq rpm rpm-build cpio tar xz zstd kmod perl-interpreter openssl gzip findutils grep gawk sed diffutils"
date -Is >submission-started
copr-cli buildcustom --nowait --timeout 1200 -r fedora-rawhide-aarch64 \
    --script worker --script-chroot fedora-rawhide-x86_64 --script-builddeps "$deps" \
    --script-resultdir result "$project" 2>&1 | tee submission.log
sed -n 's/^Created builds: \([0-9]*\)$/\1/p' submission.log >build-id
[[ $(<build-id) =~ ^[1-9][0-9]{6,9}$ ]]
date -Is -d '+5 minutes' >next-build-check
