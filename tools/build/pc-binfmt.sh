#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
[[ $# == 2 && $EUID == 0 && $2 == /* && $2 != *:* && $2 != *\\* ]]
awk '$1==0 && $2!=0 && $3==1 {ok=1} END{exit !ok}' /proc/self/uid_map
emulator=$2
mount -t binfmt_misc none "$1"
printf '%s\n' ":uke-arm64:M::\\x7fELF\\x02\\x01\\x01\\x00\\x00\\x00\\x00\\x00\\x00\\x00\\x00\\x00\\x02\\x00\\xb7\\x00:\\xff\\xff\\xff\\xff\\xff\\xff\\xff\\x00\\xff\\xff\\xff\\xff\\xff\\xff\\xff\\xff\\xfe\\xff\\xff\\xff:$emulator:F" >"$1/register"
