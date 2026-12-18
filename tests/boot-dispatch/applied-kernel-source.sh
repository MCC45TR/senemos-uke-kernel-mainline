#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Replay the source callback using only the affected files of an applied tree.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 1 ]] || { echo "Usage: $0 APPLIED_LINUX_TREE" >&2; exit 2; }
src=$(realpath -e -- "$1")
repo=$(realpath -e -- "$(dirname "$0")/../..")
hook=$repo/packaging/rpm/kernel/with-unified-boot-proof.sh
patches=("$repo/kernel/patches/dm/android-default-key-737.patch"
    "$repo/kernel/patches/fs/0001-fs-move-userspace-init-fs-on-pivot-root.patch"
    "$repo/kernel/patches/fs/0002-fs-preserve-pid1-shared-filesystem-state.patch")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
mkdir "$work/tree" "$work/tmp"
export TMPDIR=$work/tmp GIT_CEILING_DIRECTORIES=$work
cd "$src"
cp --parents include/linux/{blk_types,blk-crypto}.h block/{bio,blk-crypto-fallback}.c \
    fs/crypto/block.c fs/fs_struct.c drivers/md/{Kconfig,Makefile,dm-default-key.c} "$work/tree"
cd "$work/tree"
inventory() {
    find . -type f -print0 |sort -z |xargs -0 sha256sum
}
inventory >"$work/applied"
git apply --reverse "${patches[2]}" "${patches[1]}" "${patches[0]}"
mkdir -p native-profile/packaging/native
cat >builder <<'BUILD'
make -C "$kernel" O="$out" "${release_args[@]}" -j"$jobs" Image modules qcom/sm7675-xiaomi-uke.dtb
make -C "$kernel" O="$out" "${release_args[@]}" -j"$jobs" Image
BUILD
cat >native-profile/packaging/native/check-migration-boot-config731.sh <<'CHECK'
bash "$kernel/native-generated/dm-verity/project-config.sh"
CHECK
cat >probe <<'PROBE'
#!/usr/bin/bash
set -Eeuo pipefail
cd "$1"
sha256sum --quiet --strict -c ../applied
echo "$2" >>../observed
exit "$2"
PROBE
chmod 0700 probe
inventory >"$work/before"
for status in 0 1 86; do
    rc=0
    bash "$hook" builder "$PWD" --with-applied-source ./probe "$status" || rc=$?
    [[ $rc == "$status" && -z $(find "$TMPDIR" -mindepth 1 -print -quit) ]]
    inventory |cmp - "$work/before"
done
printf '%s\n' 0 1 86 |cmp - "$work/observed"
echo 'Applied-source callback preserved three exit statuses and restored every source file'
