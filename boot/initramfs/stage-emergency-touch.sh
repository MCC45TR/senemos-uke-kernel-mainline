#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Files are admitted individually from the reviewed Uke firmware RPM.
set -Eeuo pipefail
[[ $# == 2 && -d $1 && -d $2 ]]
source_dir=$1 destination=$2
(
    cd "$source_dir"
    for path in csot/normal.bin tm/normal.bin; do
        [[ -f $path && ! -L $path && $(stat -c %s "$path") == 245760 ]]
    done
    sha256sum --check --strict <<'HASHES'
a4f949fb89c7eaad9da85a5885cd2dcc1fffbf08bc1e7ffe9f0bb97c1769b310  csot/normal.bin
12ce2693b965a35e3469984fd95afebb4c0a740ca908159b0a5e6bdad5968619  tm/normal.bin
71aef2c9cb076992714858bd3861590e7329c82098501c19a7075b00c9540727  odm-NOTICE.xml.gz
HASHES
)
for variant in csot tm; do
    install -Dm644 "$source_dir/$variant/normal.bin" "$destination/qcom/uke/touch/$variant/normal.bin"
done
install -m644 "$source_dir/odm-NOTICE.xml.gz" "$destination/odm-NOTICE.xml.gz"
