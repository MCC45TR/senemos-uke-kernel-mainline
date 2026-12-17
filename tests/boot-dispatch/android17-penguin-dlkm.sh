#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Offline, local development outputs only.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 3 ]] || { echo "Usage: $0 DEV MODULE_TREE PRODUCT_OUT" >&2;exit 2; }
make_image=$(realpath -e "$(dirname "$0")/../../boot/android17/penguin/vendor-dlkm.sh")
dev=$(realpath -e "$1")
tree=$(realpath -e "$2")
product=$(realpath -e "$3")
work=$(mktemp -d /dev/shm/uke-dlkm.XXXXXXXX)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
for run in first second;do
    bash "$make_image" "$dev" "$tree" "$product" "$run"
    (cd "$run";sha256sum --strict --quiet -c SHA256SUMS)
    bash "$make_image" --system "$dev" "$tree" "$product" "system-$run"
    (cd "system-$run";sha256sum --strict --quiet -c SHA256SUMS)
done
diff -qr first second
diff -qr system-first system-second
if bash "$make_image" "$dev" "$tree" "$product" first;then exit 1;fi
cp -r "$tree" modules
reject() {
    (cd modules;find . -type f ! -name SHA256SUMS -print0 |sort -z|xargs -0 sha256sum >SHA256SUMS)
    if bash "$make_image" "${@:2}" "$dev" modules "$product" refused >refusal 2>&1;then
        echo "Unexpected acceptance of $1" >&2
        exit 1
    fi
    [[ ! -e refused && ! -L refused ]]
}
sys=modules/system_dlkm/lib/modules
ln -s modules.load "$sys/link"
reject system-link --system
unlink "$sys/link"
sed -i '/fuse\.ko$/d' "$sys/modules.load"
reject missing-fuse --system
cp system-first/modules.load "$sys/modules.load"
cp "$sys/kernel/drivers/hid/uhid.ko" uhid.original
printf X >>"$sys/kernel/drivers/hid/uhid.ko"
reject altered-uhid --system
cp uhid.original "$sys/kernel/drivers/hid/uhid.ko"
root=modules/vendor_dlkm/lib/modules/uke-display
mkdir "$root/extra"
reject directory
rmdir "$root/extra"
ln -s modules.load "$root/alias"
reject symlink
unlink "$root/alias"
echo 'blocklist msm' >"$root/modules.blocklist"
reject blocklist
: >"$root/modules.blocklist"
cp "$root/modules.dep" saved
sed -i '1s/$/ kernel\/drivers\/gpu\/drm\/msm\/msm.ko/' "$root/modules.dep"
reject dependency
cp saved "$root/modules.dep"
sed -i '1d' "$root/modules.load"
reject inventory
cp first/modules.load "$root/modules.load"
# Refresh the nested hashes too. The original module archive must still win.
path=kernel/drivers/gpu/drm/msm/msm.ko
printf X >>"$root/$path"
hash=$(sha256sum <"$root/$path"|cut -d' ' -f1)
sed -i "\|/$path$|s/^[0-9a-f]\\{64\\}/$hash/" modules/modules.verified
hash=$(sha256sum <modules/modules.verified|cut -d' ' -f1)
sed -i "/  modules.verified$/s/^[0-9a-f]\\{64\\}/$hash/" modules/senemos.txt
reject module
grep -Fq "$path: FAILED" refusal
echo 'PASS reproducible system_dlkm and vendor_dlkm, collision, path, blocklist, dependency, inventory and forged module checks'
