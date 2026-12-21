#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
root=$(realpath "$1")
layer=$(dirname "$(realpath "$0")")
src=$root/sound/soc/qcom/qdsp6/q6apm.c
tmp=$(mktemp -d)
trap 'rm -f "$tmp"/{test.c,test.o,test,response.inc}; rmdir "$tmp"' EXIT
cd "$tmp"
sed -n '/^	case APM_CMD_RSP_GET_SPF_STATE:/,/^		case APM_CMD_SHARED_MEM_MAP_REGIONS:/{ /case APM_CMD_SHARED_MEM_MAP_REGIONS:/!p; }' "$src" >response.inc
{
sed '/^\/\* DRIVER \*\//,$d' "$layer/fixture.c"
sed -n '/^static int q6apm_uke_query_state(/,/^}/p' "$src"
sed -n '/^\/\* DRIVER \*\//,$p' "$layer/fixture.c"
} >test.c
grep -q 'of_machine_is_compatible("xiaomi,uke") && !apm->spf_seen' "$src"
grep -q 'hdr->token != apm->state_token' "$src"
for cc in gcc clang;do
    "$cc" -Wall -Wextra -Werror -O2 -fsanitize=undefined -fno-sanitize-recover=all -c test.c -o test.o
    gcc -fsanitize=undefined test.o -o test
    ./test
done
