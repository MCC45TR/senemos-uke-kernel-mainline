#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Local synthetic transfer. No tablet, network or root access.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $EUID != 0 && $# == 0 && $(uname -sm) == 'Linux x86_64' ]]
base=$(realpath -e "$(dirname "$0")/../..")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
(( $(df -B1 --output=avail . |tail -1)>10*1024*1024*1024 ))
"${CXX:-g++}" -std=c++17 -O2 -Wall -Wextra -Werror -Wconversion -pedantic \
    "$base/tools/boot/receive-fedora-dualboot.cpp" -lzstd -lcrypto -o receive
mkdir backup root root/home
dd if=/dev/urandom of=root/home/payload bs=1M count=4 status=none
ln root/home/{payload,second}
bytes=$((193*1024*1024+4096))
limit=$((16*1024*1024))
truncate -s "$bytes" disk
mkfs.ext4 -q -F -L UKE_LINUX -b 4096 -d root disk
e2image -ra disk reference
digest(){ sha256sum <"$1" |cut -c1-64; }
pin=$(digest reference)
e2image -ra disk - |zstd -q1c >stream
reject(){
    local stream=$1 pattern=$2
    shift 2
    if ./receive "$@" <"$stream" >failure 2>&1;then exit 1;fi
    grep -Fq "$pattern" failure
    [[ -z $(find backup -mindepth 1 -print -quit) ]]
}
head -c -1 stream >truncated
reject truncated Truncated "$bytes" "$pin" "$limit" backup
cat stream stream >double
reject double Trailing "$bytes" "$pin" "$limit" backup
reject stream Oversized $((bytes-4096)) "$pin" "$limit" backup
reject stream 'Wrong expanded' $((bytes+4096)) "$pin" "$limit" backup
reject stream 'backup budget' "$bytes" "$pin" 4096 backup
reject stream mismatch "$bytes" "$(printf %064d 0)" "$limit" backup
reject stream 'Invalid transfer' "$bytes" bad "$limit" backup
ln -s backup alias
reject stream 'private directory' "$bytes" "$pin" "$limit" alias
chmod 0755 backup
reject stream 'private directory' "$bytes" "$pin" "$limit" backup
chmod 0700 backup
for item in '1080:X' '1082:\x02' '1120:\x04' '1144:X' '1360:\x01';do
    cp --sparse=always reference bad
    printf '%b' "${item#*:}"|dd conv=notrunc of=bad bs=1 seek="${item%:*}" status=none
    zstd -q1c bad >invalid
    reject invalid 'Expected clean' "$bytes" "$(digest bad)" "$limit" backup
done
ln -s ../reference backup/fedora.ext4
if ./receive "$bytes" "$pin" "$limit" backup <stream >failure 2>&1;then exit 1;fi
grep -Fxq 'Destination exists' failure
[[ -L backup/fedora.ext4 && $(digest reference) == "$pin" ]]
unlink backup/fedora.ext4
./receive "$bytes" "$pin" "$limit" backup <stream
file=backup/fedora.ext4
[[ $(stat -c %a:%h:%s "$file") == "400:1:$bytes" && $(stat -c %b "$file") -lt $((limit/512)) ]]
cmp "$file" reference
e2fsck -fn "$file" >/dev/null
debugfs -R 'cat /home/second' "$file" 2>/dev/null |cmp - root/home/payload
if ./receive "$bytes" "$pin" "$limit" backup <stream >failure 2>&1;then exit 1;fi
grep -Fxq 'Destination exists' failure
cmp "$file" reference
echo 'PASS private sparse transfer, exact readback, limits, filesystem checks and refusals'
