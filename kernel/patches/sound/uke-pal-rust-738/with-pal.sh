#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Stage the read-only mixer input check and isolate the experimental encoder.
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
fields=$p/uke_fs19xx_pal_fields.rs
reader=$p/uke_fs19xx_pal_input.rs
changed=("$p"/uke-fs19xx-{runtime.c,readback.c,readback.h,enable-control.h})
(cd "$assets"; sha256sum --quiet --strict -c SHA256SUMS)
sha256sum --strict -c "$assets/preimages.sha256"
grep -Eq '^snd-q6apm-y .* uke-fs19xx-runtime\.o( |$)' "$p/Makefile"
[[ ! -L $p/Makefile && -f $p/Makefile ]]
for path in "$candidate" "$encoder" "$reader" "$fields"; do
    [[ ! -e $path && ! -L $path ]]
done
scratch=$(mktemp -d)
for path in "${changed[@]}"; do [[ -f $path && ! -L $path ]]; done
cp -p "$p/Makefile" "$scratch/Makefile"
cp -p "${changed[@]}" "$scratch/"
restore() {
    local result=$?
    trap - EXIT
    rm -f -- "$candidate" "$encoder" "$reader" "$fields" || result=1
    cp -p "$scratch"/uke-fs19xx-* "$p/" || result=1
    cp -p "$scratch/Makefile" "$p/Makefile" || exit 1
    sha256sum --strict -c "$assets/preimages.sha256" || result=1
    rm -rf -- "$scratch"
    exit "$result"
}
trap restore EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
git apply --check --whitespace=error "$assets/input.patch"
git apply --whitespace=error "$assets/input.patch"
mkdir -p "$scratch/$p"
cp "$p/uke-fs19xx-runtime.c" "$scratch/$p/"
(cd "$scratch"; git apply --check --whitespace=error "$assets/prepare.patch"
 git apply --whitespace=error "$assets/prepare.patch")
install -m644 "$scratch/$p/uke-fs19xx-runtime.c" "$candidate"
install -m644 "$assets/uke_fs19xx_pal.rs" "$encoder"
install -m644 "$assets/uke_fs19xx_pal_input.rs" "$reader"
install -m644 "$assets/uke_fs19xx_pal_fields.rs" "$fields"
cat >> "$p/Makefile" <<'KBUILD'

# Both read-only checks are part of the shipping module.
snd-q6apm-$(CONFIG_RUST) += uke_fs19xx_pal_input.o

# Neither of these objects is installed.
always-$(CONFIG_RUST) += uke_fs19xx_pal.o uke-fs19xx-pal-runtime.o
CFLAGS_uke-fs19xx-pal-runtime.o += -DMODULE
KBUILD
sha256sum --strict -c "$assets/postimages.sha256"
bash "$assets/check.sh" "$root" "$mode"
"$@"
sha256sum --strict -c "$assets/postimages.sha256"
