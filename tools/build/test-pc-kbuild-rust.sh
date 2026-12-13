#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Exercise Kbuild's host and kernel warning flags with the active toolchain.
set -Eeuo pipefail
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
cd "$scratch"
printf '#![no_std]\npub fn sample() {}\n' >clean.rs
printf '#![no_std]\npub fn sample() { let unused = 1; }\n' >warn.rs
for key in KRUSTFLAGS HOSTRUSTFLAGS; do
    [[ ${!key:-} == -Dwarnings ]] || { echo "Missing Rust warning policy for $key" >&2; exit 1; }
    compiler=(rustc --edition 2021 --emit=metadata --crate-type=lib "${!key}" "$@")
    "${compiler[@]}" clean.rs
    if "${compiler[@]}" warn.rs 2>diagnostic; then
        echo "Unexpected Rust warning acceptance for $key" >&2
        exit 1
    fi
    grep -Fq 'error: unused variable' diagnostic || { cat diagnostic >&2; exit 1; }
done
echo 'Rust warnings rejected for host and kernel code'
