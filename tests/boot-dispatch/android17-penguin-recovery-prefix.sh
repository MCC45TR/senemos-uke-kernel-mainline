#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC-only synthetic Android header and AVB footer, no tablet inputs.
set -Eeuo pipefail
umask 077
export LC_ALL=C
tool=$(realpath -e "$(dirname "$0")/../../boot/android17/penguin/recovery-prefix.sh")
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
(( $(df -B1 --output=avail .|tail -1)>2147483648 ))
digest(){ sha256sum <"$1" |cut -c1-64; }
printf 'ANDROID!' >prefix
truncate -s 8192 prefix
make_fixture(){
    cp prefix recovery_a.img
    avbtool add_hash_footer --image recovery_a.img --partition_size 104857600 \
        --partition_name "$1" --salt "$(digest prefix)" --hash_algorithm sha256
}
make_fixture recovery
full=$(digest recovery_a.img)
"$tool" a recovery_a.img "$full" result
(cd result;sha256sum --strict -c SHA256SUMS)
cmp prefix result/recovery.prefix
jq -e --arg pin "$full" --arg p "$(digest prefix)" '
    .slot=="a" and .partition_sha256==$pin and .prefix_sha256==$p and
    .prefix_bytes==8192 and .flash_targets==[]' result/measurement.json >/dev/null
reject(){
    if "$tool" "$1" "$2" "$3" bad >reason 2>&1;then echo "accepted $1 $2" >&2;exit 1;fi
    [[ ! -e bad && -z $(find . -name 'bad.work.*' -print -quit) ]]
}
reject b recovery_a.img "$full"
reject a recovery_a.img "$(digest prefix)"
ln -s recovery_a.img recovery_b.img
reject b recovery_b.img "$full"
chmod 644 recovery_a.img
reject a recovery_a.img "$full"
chmod 600 recovery_a.img
printf 'x' |dd of=recovery_a.img conv=notrunc bs=1 seek=64 status=none
reject a recovery_a.img "$(digest recovery_a.img)"
make_fixture boot
reject a recovery_a.img "$(digest recovery_a.img)"
truncate -s 8192 recovery_a.img
reject a recovery_a.img "$(digest recovery_a.img)"
echo 'PASS recovery measurement and refusal of wrong slot, digest, link, mode, content, role and size'
