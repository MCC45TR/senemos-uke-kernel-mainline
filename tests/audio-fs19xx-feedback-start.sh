#!/usr/bin/bash
set -Eeuo pipefail
[[ $# == 3 ]]
parent=$(realpath "$1")
patch=$(realpath "$2")
fixture=$(realpath "$3")
dir=$(mktemp -d)
trap 'find "$dir" -depth -delete' EXIT
target=sound/soc/qcom/qdsp6/q6apm.c
mkdir -p "$dir/${target%/*}"
cp "$parent" "$dir/$target"
(
	cd "$dir"
	git -c init.defaultBranch=senemos init -q
	git apply --check --whitespace=error "$patch"
	git apply --whitespace=error "$patch"
	awk '
		/^static int (audioreach_graph_mgmt_cmd_select|audioreach_graph_mgmt_cmd|q6apm_fs19xx_start_feedback)\(/ ||
		/^int q6apm_graph_start\(/ { capture=1; ++functions }
		capture { print }
		capture && /^}/ { capture=0 }
		END { if (functions!=4 || capture) exit 1 }
	' "$target" > feedback-start.inc
	for toolchain in gcc clang; do
		"$toolchain" -std=gnu11 -Wall -Wextra -Werror -O2 -I"$dir" "$fixture" -o fixture
		./fixture
		"$toolchain" -std=gnu11 -Wall -Wextra -Werror -O1 -g \
			-fsanitize=address,undefined -fno-sanitize-recover=all -I"$dir" "$fixture" -o fixture
		./fixture
	done
	git apply --reverse --check --whitespace=error "$patch"
	git apply --reverse "$patch"
	cmp "$parent" "$target"
)
