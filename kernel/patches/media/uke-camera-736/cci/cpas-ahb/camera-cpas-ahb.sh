#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C

(( $# >= 4 )) && [[ $1 == run ]] || exit 64
assets=$(cd -- "$(dirname -- "$0")" && pwd -P)
tree=$(realpath -e -- "$2")
out=$(realpath -m -- "$3")
shift 3
patch=$assets/0001-camera-vote-cci-cpas-ahb-before-camnoc.patch

(cd "$tree"; sha256sum -c --strict --quiet "$assets/before.sha256")
git -C "$tree" apply --check --whitespace=error "$patch"
git -C "$tree" apply --whitespace=error "$patch"
restore_source() {
    local status=$?
    trap - EXIT
    git -C "$tree" apply --reverse --whitespace=error "$patch" || status=44
    (cd "$tree"; sha256sum -c --strict --quiet "$assets/before.sha256") || status=44
    exit "$status"
}
trap restore_source EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

(cd "$tree"; sha256sum -c --strict --quiet "$assets/after.sha256")
"$@"
(cd "$tree"; sha256sum -c --strict --quiet "$assets/after.sha256")

objects=(arch/arm64/kernel/uke-abl.o drivers/i2c/busses/i2c-qcom-cci.o)
result=$out/uke-camera-cpas-ahb
mkdir -p "$result"
for object in "${objects[@]}"; do
    llvm-readelf -h "$out/$object" | grep -E 'Machine:[[:space:]]+AArch64'
done
llvm-strings "$out/${objects[0]}" > "$result/boot-strings"
grep -Fx cam_ahb "$result/boot-strings"
llvm-nm --undefined-only "$out/${objects[1]}" > "$result/cci-symbols"
grep -E ' U devm_of_icc_get$' "$result/cci-symbols"
grep -E ' U icc_set_bw$' "$result/cci-symbols"
(cd "$out"; sha256sum "${objects[@]}") > "$result/objects.sha256"
install -m644 "$assets/after.sha256" "$result/source.sha256"
