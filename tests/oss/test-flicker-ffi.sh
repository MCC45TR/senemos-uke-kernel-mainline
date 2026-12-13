#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Use the production header, driver and Rust FFI together on the build PC.
set -euo pipefail
[[ $# == 1 ]]
root=$(realpath -e "$1")/drivers/media/common
here=$(cd "$(dirname "$0")" && pwd -P)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
cp "$root"/{uke-flicker-rust.rs,kernel_ffi.rs,camera_demand.rs,uke-camera-flicker-rust.h} .
gcc -std=c11 -fPIC -O2 -Wall -Wextra -Werror -UNDEBUG -I. -c "$here/flicker-ffi.c" -o ffi.o
cat >>uke-flicker-rust.rs <<'RS'

#[cfg(test)]
mod ffi_contract {
    extern "C" {
        fn check_flicker_callbacks();
    }

    #[test]
    fn camera_ffi() {
        // The host fixture owns the state and runs its callbacks synchronously.
        unsafe { check_flicker_callbacks() }
    }
}
RS
rustc --edition 2021 --test --cfg 'feature="kernel-ffi"' -C link-arg=ffi.o \
    -C overflow-checks=yes -W missing-docs -W unreachable-pub -D warnings \
    uke-flicker-rust.rs -o test
./test
