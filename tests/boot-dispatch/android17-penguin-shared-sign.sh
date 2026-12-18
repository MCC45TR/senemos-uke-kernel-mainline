#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Independent PC-only signer exercise. Discard the key and both outputs.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $EUID != 0 && ( $# == 9 || ( $# == 13 && ${10} == --guest ) ||
    ( $# == 12 && ${10} == --board ) ) ]] || {
    echo "Usage: $0 SUPER SUPER_PIN GEOMETRY SLOT V4 LOGICAL MEASURED_RECOVERY MEASUREMENT_PIN DISPATCHER [--guest FEDORA_FIXTURE LINUX_SHA NEW_LOGS | --board LIVE LIVE_SHA256]" >&2
    exit 2
}
base=$(realpath -e "$(dirname "$0")/../..")
sign=$base/boot/android17/penguin/sign-shared.sh
# shellcheck disable=SC1091
source "$base/boot/image/avb-structure.sh"
work=$(mktemp -d)
keys=$(mktemp -d /dev/shm/uke-avb.XXXXXXXX)
trap 'find "$keys" "$work" -depth -delete' EXIT
ulimit -c 0
openssl genrsa -out "$keys/guest.pem" 4096 2>"$work/generation.log"
openssl pkey -in "$keys/guest.pem" -pubout -out "$work/guest.pub"
export UKE_TEST_DIR=$work UKE_TEST_KEY=$keys/guest.pem
cat >"$work/helper" <<'HELPER'
#!/usr/bin/env bash
set -Eeuo pipefail
[[ $1 == SHA256_RSA4096 ]]
cmp "$2" "$UKE_TEST_DIR/guest.pub"
echo signed >>"$UKE_TEST_DIR/calls"
exec openssl rsautl -sign -raw -inkey "$UKE_TEST_KEY"
HELPER
chmod 0700 "$work/helper"
digest(){ sha256sum <"$1" |cut -d' ' -f1; }
child=$(avbtool info_image --image "$6/vbmeta_system.img" |awk '/^Rollback Index:/{print $NF}')
args=("${@:1:8}" "$work/guest.pub" 1 "$child")
bad=$(printf %064d 0)
reject(){
    local error=$1
    shift
    if "$sign" "$@" "$bad" "$work/helper" "$work/fail" >"$work/refused" 2>&1; then exit 1; fi
    grep -Fq "$error" "$work/refused" || { tail -10 "$work/refused" >&2;exit 1; }
    [[ ! -e $work/calls && ! -e $work/fail ]]
}
other=b
if [[ $4 == b ]];then other=a;fi
reject 'Unreviewed super' "$1" "$bad" "${args[@]:2}"
reject 'Recovery mismatch' "${args[@]:0:7}" "$bad" "${args[@]:8}"
reject 'Recovery mismatch' "${args[@]:0:3}" "$other" "${args[@]:4}"
reject 'Child index mismatch' "${args[@]:0:10}" 18446744073709551615
"$sign" "${args[@]}" "$work/request"
review=$work/request/request.txt
grep -Fxq "slot=$4" "$review"
grep -Fxq "$2  super.sha256" "$review"
grep -Fxq "$8  recovery.sha256" "$review"
grep -Fq 'uke-shared-offline-v1' "$review"
grep "_${4}[.]img$" "$1/logical.sha256" |cmp - <(tail -7 "$review")
reject 'Request differs from review' "${args[@]}"
"$sign" "${args[@]}" "$(digest "$review")" "$work/helper" "$work/signed"
[[ $(wc -l <"$work/calls") == 1 ]]
inspector=$(realpath -e "$9")
rm -- "$UKE_TEST_KEY"
unset UKE_TEST_KEY UKE_TEST_DIR
(
cd "$work/signed"
cmp ../request/request.txt request.txt
sha256sum --strict --quiet -c SHA256SUMS
uke_avb_structure vbmeta.img >handoff
uke_avb_structure vbmeta_system.img >>handoff
: >cmdline
printf 'androidboot.vbmeta.hash_alg = "sha256"\nandroidboot.vbmeta.size = "%s"\nandroidboot.vbmeta.digest = "%s"\n' \
    "$(stat -c%s handoff)" "$(digest handoff)" >config
"$inspector" --check-android-avb-handoff vbmeta.img vbmeta_system.img cmdline config
echo "PASS slot $4 shared super, measured recovery, one reviewed signing call and dispatcher"
)
if (( $# == 12 ));then
    unpack_bootimg --boot_img "$5/boot.img" --out "$work/boot" >"$work/header"
    bash "$base/tests/boot-dispatch/android17-penguin-shared-bootargs.sh" \
        "${UKE_PREPARED_LINUX:?}" "$work/boot/kernel" "$4" "$work/signed" "${UKE_FIXTURE_DISPATCHER:?}" \
        --board "$5" "${11}" "${12}"
elif (( $# == 13 ));then
    bash "$base/tests/boot-dispatch/android17-penguin-shared-guest.sh" \
        "$1" "$2" "$4" "$5" "$7" "$8" "$work/signed" "$(digest "$review")" "${@:11}"
fi
