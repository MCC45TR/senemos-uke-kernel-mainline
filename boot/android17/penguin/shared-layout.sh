#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Cross-check the declared shared slots against a verified lpdump and digest list.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 3 || ( $# == 4 && ${4:-} =~ ^[ab]$ ) ]] || exit 2
# Schema 1 has two complete sets. Schema 2 names exactly one empty group.
spec=$(jq -esr --arg selected "${4:-}" '
    select(length==1) | .[0] |
    select(.role=="penguin-shared-super" and .proof_only==true and .flash_targets==[] and
        .storage_admission=="uke-separate-fedora-v1" and .expanded_bytes==11274289152 and
        (.slots|type=="array") and
        (if .schema_version==1 then (has("empty_slot")|not) and [.slots[].slot]==["a","b"]
         elif .schema_version==2 then
            ([.slots[].slot,.empty_slot]==["a","b"] or [.slots[].slot,.empty_slot]==["b","a"])
         else false end) and
        ($selected=="" or any(.slots[];.slot==$selected)) and
        all(.slots[].logical_bytes; type=="number" and .>0 and .<=8317304832 and .%4096==0) and
        (.tail_bytes|type=="number" and .>=0 and .<11274289152 and .%4096==0)) |
    ([.slots[]|select(.slot=="a")|.logical_bytes][0] // 0),
    ([.slots[]|select(.slot=="b")|.logical_bytes][0] // 0), .tail_bytes' "$1")
readarray -t bytes <<<"$spec"
[[ ${#bytes[@]} == 3 ]]
awk -v a="${bytes[0]}" -v b="${bytes[1]}" -v tail="${bytes[2]}" '
    BEGIN {
        count=split("system system_ext product vendor odm system_dlkm vendor_dlkm", parts)
        for (i=1;i<=2;i++) {
            s=i==1?"a":"b"
            for(j=1;j<=count;j++) {
                p=parts[j] "_" s
                group[p]="xiaomi_dynamic_partitions_" s
                if ((s=="a"?a:b)>0) names[++n]=p
            }
        }
        next_sector=2048
    }
    NR==FNR {
        if ($0=="Header flags: virtual_ab_device") flags++
        if ($0=="Metadata slot count: 3") slots++
        if ($0=="  Size: 11274289152 bytes") capacity++
        if ($0=="  First sector: 2048") first++
        if ($0=="  Maximum size: 8317304832 bytes") limits++
        if ($1=="Name:") { p=$2; g="" }
        if ($1=="Group:") g=$2
        if ($1=="Attributes:") {
            if (!(p in group) || group[p]!=g || $2!="readonly" || ++seen[p]!=1) exit 1
            labels++
        }
        if ($2=="..") {
            if (NF!=6 || $1!=0 || $4!="linear" || $5!="super" || ++mapped[p]!=1) exit 1
            length_sectors[p]=$3+1
            start[p]=$6
            maps++
        }
        if ($1=="super:") {
            sub(/:$/, "", $4)
            $4+=0
            p=$5
            if (p!=names[++extents] || $2!=start[p] || $2<next_sector || $2%2048 ||
                $4-$2!=length_sectors[p] || $4<=$2 || ($4-$2)%8) exit 1
            total[substr(p,length(p))]+=($4-$2)*512
            next_sector=$4
        }
        next
    }
    NF!=2 || $1 !~ /^[0-9a-f]{64}$/ || $2!=names[++images] ".img" {exit 1}
    END {
        if (labels!=14 || maps!=n || images!=n || extents!=n || flags!=1 || slots!=1 ||
            first!=1 || capacity!=1 || limits!=2 || total["a"]+0!=a || total["b"]+0!=b ||
            11274289152-next_sector*512!=tail) exit 1
    }' "$2" "$3"
