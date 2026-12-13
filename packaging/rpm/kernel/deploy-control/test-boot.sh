#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Compare gen_init_cpio input without compiling or executing any boot code.
set -Eeuo pipefail
export LC_ALL=C
here=$(dirname "$(realpath -e "$0")")
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
cd "$scratch"
mkdir -p boot-recipe/src/boot tree/{dev,usr/bin,etc}
original=$here/../../../../boot/initramfs/make-initramfs-cpio.sh
cp "$original" boot-recipe/src/boot/
git apply --no-index --whitespace=error-all "$here/cpio-metadata.patch"
new=$PWD/boot-recipe/src/boot/make-initramfs-cpio.sh
printf '#!/usr/bin/bash\ncat "$3"\n' >dump
chmod +x dump
touch tree/etc/file
chmod 0640 tree/etc/file
ln tree/etc/file tree/usr/bin/alias
ln -s /etc/file tree/usr/bin/link
ln -s missing tree/etc/broken
bash "$original" tree "$PWD/dump" original.gz 1700000000
bash "$new" tree "$PWD/dump" current.gz 1700000000
cmp original.gz current.gz
reject() {
    if bash "$new" tree "$PWD/dump" rejected.gz 1700000000 2>log; then exit 1; fi
    [[ ! -e rejected.gz ]]
}
for path in 'a b' $'tab\tentry' $'line\nbreak' '${VAR}'; do
    touch "tree/$path"
    reject
    unlink "tree/$path"
done
ln -s $'bad\tlink' tree/bad
reject
unlink tree/bad
mkfifo tree/unsupported
reject
echo 'Archive list and refusal tests passed'
