#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Prepare a new cumulative staging directory without altering the parent.
set -euo pipefail
umask 077
export LC_ALL=C
here=$(dirname "$(realpath -e "$0")")
src=$(realpath -e "$1")
dst=$(realpath -m "$2")
[[ -d $src/files && ! -e $dst && ! -L $dst && $dst != "$src/"* ]]
(cd "$src/files"; sha256sum --strict --quiet -c "$src/port.sha256")
(cd "$src/recovery"; sha256sum --strict --quiet -c SHA256SUMS)
work=$(mktemp -d "$(dirname "$dst")/.xbc.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
out=$work/uke-740
cp -a --reflink=auto "$src" "$out"
# Both the composition and final touch checks pin the full kernel ABI.
old=$3
new=$4
[[ $old =~ ^7\.4\.0-([1-9][0-9]*)-unstable$ ]]
[[ $new == "7.4.0-$((BASH_REMATCH[1] + 1))-unstable" ]]
for check in build-with-devel.sh verify-touch-740.sh; do
    file=$out/$check
    [[ $(grep -Fo "$old" "$file" | wc -l) == 1 ]]
    sed -i "s/${old//./[.]}/$new/" "$file"
    [[ $(grep -Fo "$new" "$file" | wc -l) == 1 ]]
done
hash() { sha256sum "$1" | cut -c1-64; }
replace_hash() {
    local file=$1 old=$2 new=$3 name=$4
    test "$(grep -Fxc "$old  $name" "$file")" = 1
    sed -i "s/^$old  /$new  /" "$file"
    test "$(grep -Fxc "$new  $name" "$file")" = 1
}
cd "$out/files"
before=$(hash init/main.c)
[[ $before == 2fd7b04fb51568cdace70bc45acdea82bb7e8235216fac5c1879b4f9f89856ab ]]
git apply --whitespace=error "$here/change.patch"
after=$(hash init/main.c)
replace_hash "$out/port.sha256" "$before" "$after" init/main.c
sha256sum --strict --quiet -c "$out/port.sha256"
mkdir -p "$work/pair/init"
cp init/main.c "$work/pair/init/main.c"
cd "$work/pair"
git apply --whitespace=error --include=init/main.c "$src/recovery/change.patch"
paired=$(hash init/main.c)
git apply -R --whitespace=error "$here/change.patch"
original=$(hash init/main.c)
cd "$out/recovery"
replace_hash preimage.sha256 "$before" "$after" init/main.c
replace_hash postimage.sha256 "$original" "$paired" init/main.c
for f in preimage.sha256 postimage.sha256; do
    replace_hash SHA256SUMS "$(hash "$src/recovery/$f")" "$(hash "$f")" "$f"
done
sha256sum --strict --quiet -c SHA256SUMS
cd "$work"
mv -T --no-clobber "$out" "$dst"
test ! -e "$out"
echo "Bootconfig checked before and after the Recovery patch"
