#!/usr/bin/bash
set -Eeuo pipefail
[[ $# == 1 ]]
tree=$(realpath -e "$1")
contracts=$(cd -- "$(dirname -- "$0")" && pwd)
out=$(mktemp -d)
trap 'rm -f "$out"/{mic-trigger.h,crash-worker.h,pas-prepare.h,contract}; rmdir "$out"' EXIT
extract() {
    sed -n "/^static .* $1(/,/^}/p" "$tree/$2" > "$out/$3"
    [[ -s $out/$3 ]]
}
extract q6apm_lpass_dai_trigger sound/soc/qcom/qdsp6/q6apm-lpass-dais.c mic-trigger.h
extract rproc_crash_handler_work drivers/remoteproc/remoteproc_core.c crash-worker.h
extract qcom_pas_prepare_stop drivers/remoteproc/qcom_q6v5_pas.c pas-prepare.h
flags=()
if [[ ${UKE_SANITIZE:-0} == 1 ]]; then
    flags=(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
fi
"${CC:-cc}" -std=gnu11 -O2 -Wall -Wextra -Werror -UNDEBUG "${flags[@]}" \
    -I"$out" -I"$tree/include" "$contracts/uke-adsp-lifecycle.c" -o "$out/contract"
"$out/contract"
