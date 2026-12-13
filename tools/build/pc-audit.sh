#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
umask 077
here=$(dirname "$(realpath -e "$0")")
cd "$1"
rustc --edition 2024 -O -Dwarnings "$here/pc-payload-audit.rs" -o check-architecture
./check-architecture root
for archive in {shared,proof,userdata.img,provision-capture.img,provision-write.img}/initramfs.cpio.gz \
        linux.gz android.gz first-stage.gz; do
    gzip -dc "$archive" | ./check-architecture
done
echo 'Verified target ELF architecture and script interpreters in RPM tree and eight boot archives'
