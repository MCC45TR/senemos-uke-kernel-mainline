#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
export LC_ALL=C

if [[ $# != 4 || ! -x $1 || ! -s $2 || ! -d $3 ]]; then
    echo 'Usage: make-uke-el2-entry-initramfs.sh GEN_INIT_CPIO INIT_SOURCE WORK_DIRECTORY PROFILE' >&2
    exit 64
fi
gen_init_cpio=$(realpath -e "$1")
source=$(realpath -e "$2")
cd "$3"
test ! -e init && test ! -e boot-initramfs.cpio.gz
test "$(uname -m)" = aarch64
options=()
case $4 in
    no-call-diskless) ;;
    query-only-diskless) options+=(-DUKE_EL2_QUERY_INITRAMFS) ;;
    *) exit 64 ;;
esac
c++ -std=c++20 -O2 -Wall -Wextra -Werror -static "${options[@]}" "$source" -o init
readelf -h init | grep -E '^ *Machine: +AArch64$'
readelf -l init > init.segments
if grep -F 'Requesting program interpreter' init.segments; then exit 65; fi
if ./init > init.non-pid1 2>&1; then exit 65; else test "$?" = 64; fi
grep -Fx 'UKE_EL2_INITRAMFS stage=not-pid1' init.non-pid1

cat > initramfs.list <<'LIST'
dir /dev 0755 0 0
nod /dev/console 0600 0 0 c 5 1
nod /dev/tty0 0600 0 0 c 4 0
dir /proc 0555 0 0
dir /sys 0555 0 0
file /init init 0755 0 0
LIST
"$gen_init_cpio" -t "${SOURCE_DATE_EPOCH:?}" initramfs.list | gzip -n > boot-initramfs.cpio.gz
gzip -dc boot-initramfs.cpio.gz | cpio -it --quiet > initramfs.members
printf '%s\n' dev dev/console dev/tty0 proc sys init | cmp - initramfs.members
