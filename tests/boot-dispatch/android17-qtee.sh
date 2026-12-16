#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Rebuild the private product inputs twice and exercise the input boundaries.
set -Eeuo pipefail
umask 077
[[ $# == 4 ]] || {
    echo "Usage: $0 BUILDER_REPOSITORY ROM_MOUNT_TREE SIGNED_TRANSPORT_RPM TRUST_DB" >&2
    exit 2
}
testdir=$(cd -- "$(dirname -- "$0")" && pwd)
src=$testdir/../../boot/initramfs/android
tool=$src/prepare-android17-qtee.sh
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
stock=$tmp/stock
rpm=$3
jq -r '(.transport.vendor_files|keys[]|"vendor/"+.),
       (.transport.listener_files|keys[]|"vendor/lib64/"+.),
       (.policy.stock_files|keys[])' "$src/evolutionx-uke-20260821-qtee.json" > "$tmp/paths"
[[ $(sort -u "$tmp/paths" | wc -l) == 44 ]]
while IFS= read -r file; do
    install -Dm600 "$2/$file" "$stock/$file"
done < "$tmp/paths"
args=("$1" "$stock" "$rpm" "$4")
for name in first second; do
    "$tool" "${args[@]}" "$tmp/$name"
    (
        cd "$tmp/$name"
        echo '624acee7a518e4251328f808832b5d82b4e85c7fd4d3c1fcab7bfc8dcf17ff7a  SHA256SUMS' |
            sha256sum -c --strict --quiet
        sha256sum -c --strict --quiet SHA256SUMS
        awk '$4=="overlay" {print $1 "  " $5}' "$testdir/android17-vm-qtee.tsv" |
            sha256sum -c --strict --quiet
    )
done
diff -qr "$tmp/first" "$tmp/second"
reject() {
    if "$tool" "${args[@]}" "$tmp/rejected" > "$tmp/log" 2>&1; then
        echo "Unexpected acceptance of $1" >&2
        exit 1
    fi
    [[ ! -e $tmp/rejected && ! -L $tmp/rejected ]]
}
for file in vendor/etc/init/qseecomd.rc vendor/lib64/android.hardware.keymaster@4.1.so \
        vendor/lib64/librpmb.so odm/etc/selinux/odm_sepolicy.cil; do
    printf 'changed\n' >> "$stock/$file"
    reject "$file"
    install -m600 "$2/$file" "$stock/$file"
done
mv "$stock/vendor" "$tmp/original"
ln -s "$tmp/original" "$stock/vendor"
reject 'linked vendor mount'
unlink "$stock/vendor"
mv "$tmp/original" "$stock/vendor"
args[2]=$tmp/paths
reject 'wrong RPM'
args[2]=$rpm
if "$tool" "${args[@]}" "$tmp/first" 2>/dev/null; then exit 1; fi
diff -qr "$tmp/first" "$tmp/second"
echo 'Verified repeatable QTEE inputs and rejection controls.'
