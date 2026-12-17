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
    if (argc != 7 || openpty(&a, &b, nullptr, &t, nullptr)) return 2;
    const auto start = [&](int fd, bool source) {
        const auto pid = fork();
        if (pid < 0) _exit(2);
        if (!pid) {
            if (dup2(fd, 0) < 0) _exit(127);
            close(a);
            close(b);
            if (source) execl("./send", "send", argv[1], "disk", argv[2], nullptr);
            else execl("./receive", "receive", "--paired", argv[3], argv[4], argv[5], argv[6], "out", nullptr);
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
"${cxx[@]}" -DUKE_FEDORA_TLS "$base/tools/boot/receive-fedora-dualboot.cpp" -lssl -lcrypto -lzstd -o receive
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
exchange(){
    timeout 60 ./pty "$first/device" "$pin" "$@" >result 2>log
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
echo 'PASS paired Fedora transfer and rejection cases'
