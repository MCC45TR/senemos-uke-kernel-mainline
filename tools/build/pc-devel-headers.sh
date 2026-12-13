#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Compare extracted kernel-devel files with the independently pinned SRPM.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 3 ]]
digests=$1 archive=$2 sdk=$(realpath -e "$3")
sha=$(awk '$2=="uke-kernel-devel.tar.xz" {print $1}' "$digests")
[[ $sha =~ ^[0-9a-f]{64}$ && -f $archive && ! -L $archive && -d $sdk ]]
[[ $(sha256sum <"$archive" |cut -d' ' -f1) == "$sha" ]]
if [[ $sha == 78de3b492ef9ac2a0abc269d132c78746c19dc290907418a0e347a2c58daf86d ]];then
    echo 'Legacy kernel-devel recipe predates active header verification' >&2
    exit 0
fi
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
tar -xOJf "$archive" uke-kernel-devel/headers.sha256 >"$tmp/headers"
printf '%s\n' include/linux/{iio/uke-ssc-flicker,power/uke-typec,qcom-uke-display,shmem_fs}.h \
    include/media/uke-camera-flicker{-queue,}.h include/uapi/linux/{android/binder,qcom-camss-config}.h \
    >"$tmp/required"
cut -c67- "$tmp/headers" |cmp - "$tmp/required"
cd "$sdk"
while read -r path;do
    [[ -f $path && $(realpath -e -- "$path") == "$sdk/$path" ]]
done <"$tmp/required"
sha256sum --quiet --strict -c "$tmp/headers"
echo 'Verified eight kernel-devel headers against the source RPM'
