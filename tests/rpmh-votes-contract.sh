#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
source_file=$(realpath -e -- "$1")
fixture=$(realpath -e -- "$2")
temp=$(mktemp -d)
trap 'rm -rf -- "$temp"' EXIT
awk '
    /^#define (DDR_STATS_MAGIC_KEY|DDR_STATS_MAX_NUM_MODES|DDR_STATS_MAGIC_KEY_ADDR|DDR_STATS_NUM_MODES_ADDR|DDR_STATS_ENTRY_START_ADDR|RPMH_V4_NUM_VOTERS|DDR_VOTE_[A-Z_]+)[ \t]/ { print }
    /^struct (ddr_stats_entry|ddr_stats_data) \{/ { structure = 1 }
    structure { print; if (/^};/) structure = 0 }
    /^static int qcom_(ddr_stats_count|ddr_vote_offset|rpmh_read_votes|ddr_votes_show|cx_votes_show)\(/ { function_body = 1 }
    function_body { print; if (/^}/) function_body = 0 }
' "$source_file" > "$temp/votes.inc"
"${CC:-cc}" -I "$temp" -std=gnu11 -O1 -Wall -Wextra -Werror -Wno-unused-parameter \
    -Wno-sign-compare -fsanitize=undefined "$fixture" -o "$temp/check"
"$temp/check"
