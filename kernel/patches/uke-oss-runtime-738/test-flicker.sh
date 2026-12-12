#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cp -- "$1"/drivers/media/common/{camera_demand.rs,uke-flicker-rust.rs} "$tmp/"
cp -- "$(dirname "$0")/flicker.rs" "$tmp/"
printf '\n#[cfg(test)] mod flicker;\n' >> "$tmp/uke-flicker-rust.rs"
rustc --edition=2021 --test -D warnings -C overflow-checks=yes "$tmp/uke-flicker-rust.rs" -o "$tmp/test"
"$tmp/test"
