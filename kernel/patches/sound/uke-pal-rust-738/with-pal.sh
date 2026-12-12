#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Build isolated Kbuild objects. Never edit the active runtime or its object list.
set -Eeuo pipefail
export LC_ALL=C
[[ $# -ge 4 ]]
root=$(realpath -e "$1")
assets=$(realpath -e "$2")
mode=$3
shift 3
cd "$root"
p=sound/soc/qcom/qdsp6
candidate=$p/uke-fs19xx-pal-runtime.c
encoder=$p/uke_fs19xx_pal.rs
(cd "$assets"; sha256sum --quiet --strict -c SHA256SUMS)
sha256sum --strict -c "$assets/preimages.sha256"
grep -Eq '^snd-q6apm-y .* uke-fs19xx-runtime\.o( |$)' "$p/Makefile"
[[ ! -L $p/Makefile && -f $p/Makefile ]]
for path in "$candidate" "$encoder"; do
    [[ ! -e $path && ! -L $path ]]
done
scratch=$(mktemp -d)
cp -p "$p/Makefile" "$scratch/Makefile"
restore() {
    local result=$?
    trap - EXIT
    rm -f -- "$candidate" "$encoder" || result=1
    cp -p "$scratch/Makefile" "$p/Makefile" || exit 1
    sha256sum --strict -c "$assets/preimages.sha256" || result=1
    rm -rf -- "$scratch"
    exit "$result"
}
trap restore EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
mkdir -p "$scratch/$p"
cp "$p/uke-fs19xx-runtime.c" "$scratch/$p/"
(cd "$scratch"; git apply --check --whitespace=error "$assets/prepare.patch"
 git apply --whitespace=error "$assets/prepare.patch")
install -m644 "$scratch/$p/uke-fs19xx-runtime.c" "$candidate"
install -m644 "$assets/uke_fs19xx_pal.rs" "$encoder"
cat >> "$p/Makefile" <<'KBUILD'

# Compile for the build-host link check only. No module or built-in target.
always-$(CONFIG_RUST) += uke_fs19xx_pal.o uke-fs19xx-pal-runtime.o
CFLAGS_uke-fs19xx-pal-runtime.o += -DMODULE
KBUILD
sha256sum --strict -c "$assets/postimages.sha256"
bash "$assets/check.sh" "$root" "$mode"
"$@"
sha256sum --strict -c "$assets/postimages.sha256"
