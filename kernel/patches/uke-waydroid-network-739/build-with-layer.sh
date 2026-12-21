#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Wrap the linked boot-payload build, after applying the cumulative layers.
set -euo pipefail
assets=$(dirname "$(realpath "$0")")
(cd "$assets" && sha256sum --strict --quiet -c SHA256SUMS)
out=$(realpath -m "$1")
shift
config=boot-recipe/packaging/native/native.config
test "$#" -gt 0 && test -f "$config" && test ! -L "$config" || exit 1
backup=$(mktemp)
cp -p -- "$config" "$backup"
restore() {
    local rc=$?
    trap - EXIT
    cp -p -- "$backup" "$config" && cmp "$backup" "$config" && rm "$backup" || rc=1
    exit "$rc"
}
trap restore EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
while IFS='=' read -r key value; do
    [[ $key == CONFIG_* ]] || continue
    [[ $value == y || $value == m ]]
    bash scripts/config --file "$config" --set-val "${key#CONFIG_}" "$value"
done < "$assets/waydroid-network.config"
bash "$assets/check-waydroid-network.sh" "$config"
"$@"
bash "$assets/check-waydroid-network.sh" "$out/.config"
