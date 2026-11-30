#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
(( $# >= 4 )) && [[ $1 == run ]] || exit 64
assets=$(cd -- "$(dirname -- "$0")" && pwd -P)
tree=$(realpath -e -- "$2")
out=$(realpath -m -- "$3")
shift 3
patch=$assets/0001-clk-qcom-observe-camnoc-before-quarantine.patch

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
result=$out/uke-camera-crm-timeout
mkdir -p "$result"
owner=$tree/drivers/clk/qcom/provider/camcc-sm7675-crm-owner.h
sed -n '/^static struct cam_cc_crm_transport cam_cc_crm_owner_transport;/,/^static int cam_cc_crm_owner_fail/{ /^static int cam_cc_crm_owner_fail/!p; }' "$owner" > "$result/owner.inc"
gcc -I "$result" -std=gnu11 -Wall -Wextra -Werror "$assets/camnoc-owner-test.c" -o "$result/owner-test"
"$result/owner-test" | tee "$result/owner-test.log"
"$@"
(cd "$tree"; sha256sum -c --strict --quiet "$assets/after.sha256")

object=drivers/clk/qcom/camcc-sm7675.o
llvm-readelf -h "$out/$object" | grep -E 'Machine:[[:space:]]+AArch64'
llvm-strings "$out/$object" > "$result/camcc-strings"
grep -Fx 'CAMNOC timeout state: enabled=%#x current=%#x sequence=%#x' "$result/camcc-strings"
(cd "$out"; sha256sum "$object") > "$result/objects.sha256"
install -m644 "$assets/after.sha256" "$result/source.sha256"
