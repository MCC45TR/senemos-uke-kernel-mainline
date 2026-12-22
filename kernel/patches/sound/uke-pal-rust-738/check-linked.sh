#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Link the exact Q6APM members with only the candidate callback substituted.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 1 ]]
cd "$1"
p=sound/soc/qcom/qdsp6
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
grep -Fxq 'CONFIG_RUST=y' .config
grep -Fxq 'CONFIG_SND_SOC_QDSP6_APM=m' .config
members=()
found=0
while IFS= read -r obj; do
    [[ $obj == "$p/"*.o && -s $obj ]]
    case $obj in
        "$p/uke-fs19xx-runtime.o")
            members+=("$p/uke-fs19xx-pal-runtime.o" "$p/uke_fs19xx_pal.o")
            found=$((found + 1)) ;;
        *pal-runtime.o|*uke_fs19xx_pal.o) exit 1 ;;
        *) members+=("$obj") ;;
    esac
done < "$p/snd-q6apm.mod"
[[ $found == 1 ]]
ld.lld -r -o "$tmp/q6apm.o" "${members[@]}"
llvm-nm "$tmp/q6apm.o" > "$tmp/check.nm"
grep -E ' T uke_fs19xx_pal_encode$' "$tmp/check.nm"
grep -E ' U uke_fs19xx_pal_check_send$' "$tmp/check.nm"
llvm-nm -u "$p/uke_fs19xx_pal.o" "$p/uke_fs19xx_pal_input.o" > "$tmp/extern.nm"
if grep -E '(memcpy|memmove|alloc|panic|printk|schedule|mutex|sleep)' "$tmp/extern.nm"; then
    exit 1
fi
llvm-nm "$p/snd-q6apm.ko" > "$tmp/module.nm"
grep -E ' [tT] uke_fs19xx_pal_input$' "$tmp/module.nm"
grep -E ' [tT] uke_fs19xx_pal_model$' "$tmp/module.nm"
grep -E ' [tT] fs19xx_model_get$' "$tmp/module.nm"
grep -E ' [tT] uke_fs19xx_pal_r25$' "$tmp/module.nm"
grep -E ' [tT] fs19xx_r25_get$' "$tmp/module.nm"
grep -E ' [tT] q6apm_fs19xx_read_r25$' "$tmp/module.nm"
grep -aqF 'FS19xx DSP R25 Match' "$p/snd-q6apm.ko"
grep -aqF 'FS19xx Last Coil Match' "$p/snd-q6apm.ko"
grep -E ' [tT] fs19xx_pal_get$' "$tmp/module.nm"
grep -aqF 'FS19xx PAL Input Format' "$p/snd-q6apm.ko"
grep -Eq ' [tT] q6apm_fs19xx_prepare$' "$tmp/module.nm"
if grep -E 'uke_fs19xx_pal_(check_send|encode)' "$tmp/module.nm"; then
    exit 1
fi
grep -E ' [tT] uke_fs19xx_pal_separation$' "$tmp/module.nm"
grep -E ' [tT] q6apm_fs19xx_prepared_r25$' "$tmp/module.nm"
grep -aqF 'FS19xx Factory R25 Separation' "$p/snd-q6apm.ko"
grep -aqF 'FS19xx Prepared R25 Match' "$p/snd-q6apm.ko"
grep -aqF 'FS19xx Probe Next Prepare' "$p/snd-q6apm.ko"
