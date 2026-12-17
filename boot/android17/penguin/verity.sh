#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host functions. Use from a private working directory under set -Eeuo pipefail.
# avbtool verifies the hash tree but does not recompute the appended parity.
penguin_check_fec() (
    local img=$1 tmp size start count
    [[ -f $img && ! -L $img ]]
    size=$(stat -c%s "$img")
    tmp=$(mktemp -d ./.fec.XXXXXXXX)
    trap 'find "$tmp" -depth -delete' EXIT
    avbtool info_image --image "$img" >"$tmp/info"
    awk '
        /Hashtree descriptor:/ { trees++ }
        /Tree Offset:/ { off=$NF }
        /Tree Size:/ { len=$3 }
        /FEC num roots:/ { roots=$NF }
        /FEC offset:/ { start=$3 }
        /FEC size:/ { bytes=$3 }
        /VBMeta offset:/ { end=$3 }
        END {
            if (trees!=1 || roots!=2 || off+len!=start || start+bytes!=end ||
                start%4096 || bytes%4096 || start<=0 || bytes<=0) exit 1
            print start,bytes
        }' "$tmp/info" >"$tmp/extent"
    read -r start count <"$tmp/extent"
    [[ $start =~ ^[0-9]{1,10}$ && $count =~ ^[0-9]{1,10}$ ]]
    (( start + count < size && $(df --output=avail -B1 .|tail -1) > size+536870912 ))
    head -c "$start" "$img" >"$tmp/data"
    fec --encode --threads 2 --roots 2 "$tmp/data" "$tmp/parity" 2>"$tmp/encode.log"
    [[ $(stat -c%s "$tmp/parity") == "$((count+4096))" ]]
    cmp -s -n "$count" "$img" "$tmp/parity" "$start" 0 || {
        echo "FEC mismatch in $img" >&2
        exit 1
    }
)

penguin_dlkm_footer() (
    local part=$1 raw=$2 img=$1.img salt
    [[ $part == system_dlkm || $part == vendor_dlkm ]]
    [[ -f $raw && ! -L $raw && $(stat -c%s "$raw") == 16777216 && ! -e $img && ! -L $img ]]
    [[ $(e2label "$raw") == "$part" ]]
    e2fsck -fn "$raw" >/dev/null
    salt=$(sha256sum <"$raw" |cut -d' ' -f1)
    install -m600 "$raw" "$img"
    avbtool add_hashtree_footer --image "$img" --partition_name "$part" \
        --hash_algorithm sha256 --block_size 4096 --fec_num_roots 2 --salt "$salt"
    cmp -n 16777216 "$raw" "$img"
    avbtool info_image --image "$img" |awk -v name="$part" '
        /Partition Name:/ { if($NF!=name)exit 1; names++ }
        /Flags:/ { if($NF!="0")exit 1; flags++ }
        /Hash Algorithm:/ { if($NF!="sha256")exit 1; hashes++ }
        /Image Size:/ { if($3!=16777216)exit 1; sizes++ }
        END { if(names!=1 || flags!=2 || hashes!=1 || sizes!=1)exit 1 }'
    avbtool verify_image --image "$img"
    penguin_check_fec "$img"
)
