#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Enter a throwaway user, mount, network and PID namespace before touching binfmt.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 5 && $EUID == 0 && $$ == 1 && $(uname -m) == x86_64 ]]
root=$1 emulator=$2 work=$3 native=$4 jobs=$5
[[ $root == /* && $emulator == /* && $work == /* && $native == /* ]]
[[ $jobs =~ ^[1-9][0-9]?$ && $jobs -le 32 ]]
[[ -d $root/usr && -x $emulator && -d $work/builddir && -x $native/bin/clang ]]
awk '$1==0 && $2!=0 && $3==1 {ok=1} END {exit !ok}' /proc/self/uid_map
cmp "$emulator" "$native/tools/qemu-aarch64-static"
umask 022
mkdir -p "$work"/{fmt,root,dev,builddir/{tmp,home}}
bash "$(dirname "$(realpath -e "$0")")/pc-binfmt.sh" "$work/fmt" "$native/tools/arm64-exec"
# Overlay the read-only build root. No host home, signing secret or device nodes.
jail=$work/root
mount --bind "$root" "$jail"
mount -o remount,bind,ro "$jail"
# The package database has no interactive accounts. Give the build UID a
# name inside this mount namespace, including during Kbuild's host queries.
for file in passwd group; do
    awk -F: '$1=="builder" || $3==1000 {exit 1}' "$root/etc/$file"
    cp "$root/etc/$file" "$work/$file"
    case $file in
        passwd) echo 'builder:x:1000:1000:Build user:/builddir/home:/usr/bin/bash' ;;
        group) echo 'builder:x:1000:' ;;
    esac >>"$work/$file"
    chmod 644 "$work/$file"
    mount --bind "$work/$file" "$jail/etc/$file"
    mount -o remount,bind,ro "$jail/etc/$file"
done
mount --bind "$work/builddir" "$jail/builddir"
mount --bind "$work/builddir/tmp" "$jail/tmp"
mount --bind "$work/builddir/tmp" "$jail/var/tmp"
mount --bind "$native" "$jail/opt/pc"
mount -o remount,bind,ro "$jail/opt/pc"
mount -t proc -o nosuid,nodev,noexec proc "$jail/proc"
mount --bind "$work/dev" "$jail/dev"
for name in null zero urandom random; do
    touch "$work/dev/$name"
    mount --bind "/dev/$name" "$jail/dev/$name"
done
ln -sfnT /proc/self/fd "$work/dev/fd"
for n in 0 1 2; do
    case $n in 0) name=stdin;; 1) name=stdout;; 2) name=stderr;; esac
    ln -sfnT "fd/$n" "$work/dev/$name"
done
chown -hR 1000:1000 "$work/builddir"
trap 'chown -hR 0:0 "$work/builddir"' EXIT
# Clear all host compiler and shell settings. rpmbuild performs its own dependency checks.
env -i HOME=/builddir/home USER=builder LOGNAME=builder LANG=C.UTF-8 LC_ALL=C.UTF-8 \
    RUST_LIB_SRC=/usr/lib/rustlib/src/rust/library \
    MAKEFLAGS='SHELL=/opt/pc/bin/bash RUSTC=pc-kbuild-rustc HOSTRUSTC=pc-kbuild-rustc BINDGEN=pc-bindgen HOSTCC=pc-host-clang' \
    PATH=/opt/pc/bin:/usr/bin:/usr/sbin TZ=UTC \
    /usr/bin/chroot --userspec=1000:1000 --groups=1000 "$jail" \
    /opt/pc/bin/bash /builddir/build.sh "$jobs"
