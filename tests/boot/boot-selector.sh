#!/usr/bin/env bash
# Host-only boot choice and torn-state-write fixtures.
set -Eeuo pipefail
root=$(cd -- "$(dirname -- "$0")/../.." && pwd)
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
flags=(-std=c++17 -O2 -Wall -Wextra -Werror -Wconversion -pedantic)
"${CXX:-c++}" "${flags[@]}" "$root/boot/image/boot-selector/main.cpp" -o "$work/selector"
"${CXX:-c++}" "${flags[@]}" "$root/tests/boot/boot-selector.cpp" -o "$work/test"
"${CXX:-c++}" "${flags[@]}" "$root/tests/boot/shared-boot-trial.cpp" -o "$work/trial"
"$work/test" "$work"
"$work/trial" "$work"
"$work/selector" choose - 1 0 0 | jq -e '.target=="fedora" and .menu==false and .timeout==0' >/dev/null
"$work/selector" choose - 0 1 0 | jq -e '.target=="android" and .menu==false and .timeout==0' >/dev/null
"$work/selector" choose - 0 0 1 | jq -e '.target=="rescue" and .menu==false and .timeout==0' >/dev/null
if "$work/selector" choose - 1 2 0; then exit 1; fi
"$work/selector" route - 1 0 0 | grep -Fx fedora
sh -n "$root/boot/image/boot-selector/shared-boot-initrd.sh"
sh "$root/tests/boot/shared-boot-routing.sh" "$root/boot/image/boot-selector/shared-boot.sh"
printf '%s\n' 'Boot selection, immediate one-OS path, cover mapping, and durable state fixtures passed.'
