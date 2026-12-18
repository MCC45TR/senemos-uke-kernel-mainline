#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Two local endpoints on a disposable PTY. No block devices or network.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $EUID != 0 && $# == 0 && $(uname -sm) == 'Linux x86_64' ]]
base=$(realpath -e "$(dirname "$0")/../..")
work=$(mktemp -d)
keys=$(mktemp -d /dev/shm/uke-pair.XXXXXXXX)
trap 'find "$work" "$keys" -depth -delete' EXIT
cd "$work"
(( $(df -B1 --output=avail . |tail -1)>10*1024*1024*1024 ))
pair=$base/tools/boot/pair-fedora-dualboot.sh
mkdir out
chmod 0755 "$keys"
if "$pair" "$keys" 2>/dev/null; then exit 1; fi
chmod 0700 "$keys"
ln -s "$keys" alias
if "$pair" "$work/alias" 2>/dev/null; then exit 1; fi
first=$("$pair" "$keys")
other=$("$pair" "$keys")
[[ $(stat -c %a "$first/device/local.key") == 600 ]]
cmp "$first/host/peer.pem" "$first/device/local.pem"
cmp "$first/device/peer.pem" "$first/host/local.pem"
cat >pty.cpp <<'CPP'
#include <pty.h>
#include <unistd.h>
#include <sys/wait.h>
#include <iostream>
int main(int argc, char** argv) {
    int a, b;
    termios t{};
    cfmakeraw(&t);
    if (argc != 8 || openpty(&a, &b, nullptr, &t, nullptr)) return 2;
    const auto start = [&](int fd, bool source) {
        const auto pid = fork();
        if (pid < 0) _exit(2);
        if (!pid) {
            if (dup2(fd, 0) < 0) _exit(127);
            close(a);
            close(b);
            if (source) execl("./send", "send", argv[1], "disk", argv[2], nullptr);
            else execl("./receive", "receive", argv[7], argv[3], argv[4], argv[5], argv[6], "out", nullptr);
            _exit(127);
        }
        return pid;
    };
    const auto from = start(b, true), to = start(a, false);
    close(a);
    close(b);
    int x, y;
    if (waitpid(from, &x, 0) != from || waitpid(to, &y, 0) != to ||
        !WIFEXITED(x) || !WIFEXITED(y) || WEXITSTATUS(x) > 1 || WEXITSTATUS(y) > 1) return 2;
    return x || y;
}
CPP
cxx=("${CXX:-g++}" -std=c++17 -O2 -Wall -Wextra -Werror)
"${cxx[@]}" pty.cpp -lutil -o pty
"${cxx[@]}" -DUKE_FEDORA_TLS "$base/tools/boot/receive-fedora-dualboot.cpp" -lssl -lcrypto -lzstd -lz -o receive
"${cxx[@]}" -DUKE_GPT_CAPTURE_TEST "$base/boot/image/provision/gpt-capture.cpp" -lcrypto -lz -o capture
if [[ -n ${UKE_FEDORA_SOURCE_FIXTURE:-} ]]; then
    ln -s "$(realpath -e "$UKE_FEDORA_SOURCE_FIXTURE")" send
else
    "${cxx[@]}" -DUKE_FEDORA_TRANSFER_TEST "$base/boot/image/provision/fedora-source.cpp" \
        -lssl -lcrypto -lzstd -lz -o send
fi
mkdir root
dd if=/dev/urandom of=root/payload bs=1M count=3 status=none
bytes=$((97*1024*1024))
limit=$((16*1024*1024))
truncate -s "$bytes" disk
mkfs.ext4 -q -F -L UKE_LINUX -b 4096 -d root disk
e2image -ra disk reference
sha256sum disk >original
pin=$(printf %064d 6)
mode=--paired
exchange(){
    timeout 60 ./pty "$first/device" "$pin" "$@" "$mode" >result 2>log
}
reject(){
    local reason=$1 rc=0
    shift
    exchange "$@" || rc=$?
    if [[ $rc != 1 || -n $(find out -mindepth 1 -print -quit) ]] || ! grep -Fq "$reason" log; then
        cat log >&2
        exit 1
    fi
}
host=$first/host
reject 'TLS verification failed' "$other/host" "$bytes" "$pin" "$limit"
cp "$host/peer.pem" "$other/host/peer.pem"
reject 'TLS verification failed' "$other/host" "$bytes" "$pin" "$limit"
reject 'Unexpected backup request' "$host" "$bytes" "$(printf %064d 5)" "$limit"
reject 'Unexpected backup request' "$host" "$((bytes+4096))" "$pin" "$limit"
reject 'backup budget' "$host" "$bytes" "$pin" 4096
chmod 0644 "$host/local.key"
reject 'Invalid private pairing file' "$host" "$bytes" "$pin" "$limit"
chmod 0600 "$host/local.key"
printf X |dd of=disk bs=1 seek=1144 conv=notrunc status=none
reject 'Offline Fedora ext4 required' "$host" "$bytes" "$pin" "$limit"
printf U |dd of=disk bs=1 seek=1144 conv=notrunc status=none
exchange "$host" "$bytes" "$pin" "$limit" || { cat log >&2; exit 1; }
sha256sum -c original
cmp reference out/fedora.ext4
(cd out && head -1 ../result |sha256sum -c -)
e2fsck -fn out/fedora.ext4 >/dev/null
mv out/fedora.ext4 baseline

# Exercise the production request format without a tablet. Build fresh
# primary and backup GPTs with Android roles and the small ext4 test root.
digest(){ sha256sum <"$1" |cut -c1-64; }
cat >layout <<EOF
label: gpt
size=1024,name=misc
size=16384,name=metadata
size=2752512,name=super
size=$((bytes/4096)),name=userdata
EOF
packet(){
    truncate -s 0 table
    truncate -s 12G table
    sfdisk -q --sector-size 4096 --no-reread --no-tell-kernel table
    printf 'GET GPT1\n' | ./capture table 4096 >"$1"
}
deny_packet(){
    if ./receive --inspect-gpt "$1" "${2:-$(digest "$1")}" >reason 2>&1;then exit 1;fi
    grep -Fq "$3" reason
}
packet original.pkt <layout
packet another.pkt <layout
sed "s/size=$((bytes/4096)),/size=$((bytes/4096+1)),/" layout |packet larger.pkt
sed '/name=metadata/d' layout |packet missing
sed 's/size=1024,/size=2048,/' layout |packet resized
cat layout <(echo 'size=1024,name=linux') |packet split
cat layout <(echo 'size=1024,name=userdata') |packet duplicate
deny_packet missing '' 'Missing Fedora backup partition'
deny_packet resized '' 'Unexpected misc'
deny_packet split '' 'Already split GPT'
deny_packet duplicate '' 'Duplicate userdata'
approved=$(digest original.pkt)
deny_packet another.pkt "$approved" 'GPT capture digest mismatch'
cp original.pkt invalid
printf X |dd of=invalid bs=1 seek=18 conv=notrunc status=none
deny_packet invalid '' 'Expected a 4K Uke GPT capture'
sed 's/^primary_header 4096 /primary_header 8192 /' original.pkt >offset
deny_packet offset '' 'Unexpected GPT capture range'
head -c -1 original.pkt >short
deny_packet short '' 'Unexpected GPT payload length'
cp original.pkt long
printf x >>long
deny_packet long '' 'Unexpected GPT payload length'
cp original.pkt corrupt
printf X |dd of=corrupt bs=1 seek=8192 conv=notrunc status=none
deny_packet corrupt '' 'GPT region digest mismatch'
ln -s original.pkt link
deny_packet link "$approved" 'Expected a private GPT capture'
chmod 0644 invalid
deny_packet invalid '' 'Expected a private GPT capture'
pin=$(tail -c 45056 original.pkt |sha256sum |cut -c1-64)
./receive --inspect-gpt original.pkt "$approved" |
    cmp - <(printf 'userdata_bytes=%s\nsnapshot_sha256=%s\n' "$bytes" "$pin")
mode=--paired-gpt
reject 'Unexpected backup request' "$host" another.pkt "$(digest another.pkt)" "$limit"
saved=$pin
pin=$(tail -c 45056 larger.pkt |sha256sum |cut -c1-64)
reject 'Unexpected backup request' "$host" larger.pkt "$(digest larger.pkt)" "$limit"
pin=$saved
exchange "$host" original.pkt "$approved" "$limit" || { cat log >&2; exit 1; }
cmp baseline out/fedora.ext4
sha256sum -c original
echo 'PASS paired GPT capture, stale layout refusal and byte-identical offline transfer'
mkdir recovery
backup=out/fedora.ext4
identity=$(stat -c '%d:%i:%s:%y:%z' "$backup")
restore_pin=$(digest reference)
measure(){
    ./receive --measure-gpt "$@" </dev/null >measurement 2>reason
}
refuse_measure(){
    local message=$1
    shift
    if measure "$@";then exit 1;fi
    grep -Fq "$message" reason || { cat reason >&2;exit 1; }
    [[ ! -s measurement && -z $(find recovery -mindepth 1 -print -quit) ]]
}
restore(){
    ./receive --restore-gpt "$@" recovery </dev/null >report 2>reason
}
refuse_restore(){
    local message=$1
    shift
    if restore "$@";then exit 1;fi
    grep -Fq "$message" reason || { cat reason >&2;exit 1; }
    [[ -z $(find recovery -mindepth 1 -print -quit) ]]
}
args=(original.pkt "$approved" "$backup" "$restore_pin" "$limit")
refuse_measure 'GPT capture digest mismatch' another.pkt "$approved" "$backup" "$restore_pin"
refuse_measure 'sealed backup' larger.pkt "$(digest larger.pkt)" "$backup" "$restore_pin"
refuse_measure 'Invalid measurement' original.pkt "$approved" "$backup" bad
refuse_measure 'SHA-256 mismatch' original.pkt "$approved" "$backup" "$pin"
refuse_restore 'GPT capture digest mismatch' another.pkt "$approved" "$backup" "$restore_pin" "$limit"
refuse_restore 'sealed backup' larger.pkt "$(digest larger.pkt)" "$backup" "$restore_pin" "$limit"
ln -s "$backup" symlink
refuse_measure 'sealed backup' original.pkt "$approved" symlink "$restore_pin"
refuse_restore 'sealed backup' original.pkt "$approved" symlink "$restore_pin" "$limit"
refuse_restore 'backup budget' original.pkt "$approved" "$backup" "$restore_pin" 4096
refuse_restore 'SHA-256 mismatch' original.pkt "$approved" "$backup" "$pin" "$limit"
(
    flock -xn 8
    refuse_measure 'locked' "${args[@]:0:4}"
    refuse_restore 'locked' "${args[@]}"
) 8<"$backup"
# Corrupt the root directory inode while retaining a valid superblock
# and an exact digest for the damaged image. Only e2fsck should catch it.
cp "$backup" damaged
chmod 0600 damaged
debugfs -w -R 'clri <2>' damaged 2>/dev/null
chmod 0400 damaged
refuse_measure 'read-only e2fsck' original.pkt "$approved" damaged "$(digest damaged)"
refuse_restore 'read-only e2fsck' original.pkt "$approved" damaged "$(digest damaged)" "$limit"
measure "${args[@]:0:4}" || { cat reason >&2;exit 1; }
exact=$(sed -n 's/^restore_nonzero_bytes=//p' measurement)
[[ $exact =~ ^[1-9][0-9]+$ ]] && (( exact>4096 && exact<limit && exact%4096==0 )) || exit 1
cmp measurement <(printf 'userdata_bytes=%s\nrestore_nonzero_bytes=%s\nreserve_bytes=8589934592\n' "$bytes" "$exact")
refuse_restore 'backup budget' "${args[@]:0:4}" "$((exact-4096))"
args[4]=$exact
restore "${args[@]}" || { cat reason >&2;exit 1; }
grep -Fxq "Verified offline restore bytes=$bytes nonzero=$exact" report
echo 'PASS measured backup matches the exact restore budget and one block less fails'
image=recovery/restored.ext4
[[ $(stat -c %a "$image") == 400 && ! $image -ef $backup ]]
cmp reference "$image"
debugfs -R 'cat /payload' "$image" 2>/dev/null |cmp - root/payload
if restore "${args[@]}";then exit 1;fi
grep -Fq 'Destination exists' reason
[[ $(stat -c '%d:%i:%s:%y:%z' "$backup") == "$identity" ]]
cmp "$backup" "$image"
echo 'PASS full offline Fedora restore, ext4 check, file readback and refusal cases'
echo 'PASS paired Fedora transfer and rejection cases'
