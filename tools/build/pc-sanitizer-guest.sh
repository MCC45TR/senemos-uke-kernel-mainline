#!/opt/pc/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Run one ARM64 sanitizer fixture on a real guest kernel.
# Linux ptrace inside a system VM retains LSan's thread inspection.
set -Eeuo pipefail
export LC_ALL=C
[[ ( $# == 1 || $# == 2 ) && -f $1 ]]
case ${2:-} in ""|--legacy|--entries) ;; *) exit 2;;esac
testbin=$(realpath -e "$1")
llvm-readelf -h "$testbin" |grep -F AArch64 >/dev/null
work=$(mktemp -d)
guest=
cleanup() {
    if [[ -n $guest ]];then kill "$guest" 2>/dev/null || :;wait "$guest" || :;fi
    if ! [[ -e $work/done ]];then tail -32 "$work/serial" >&2 || :;fi
    rm -rf -- "$work"
}
trap cleanup EXIT
trap 'exit 130' INT TERM HUP
cd "$work"
cat >init <<'INIT'
#!/bin/bash
set -eu
/bin/mount -t proc proc /proc
/bin/mount -t sysfs sysfs /sys
/bin/mount -t devtmpfs devtmpfs /dev
export ASAN_OPTIONS=detect_leaks=1:halt_on_error=1
export UBSAN_OPTIONS=halt_on_error=1
echo UKE_FIXTURE_START
result=0
arg=()
if [[ -s /argument ]];then read -r value </argument;arg+=("$value");fi
/fixture "${arg[@]}" > /tmp/stdout || result=$?
/bin/base64 /tmp/stdout
echo "UKE_FIXTURE_END=$result"
exec /bin/sleep 300
INIT
cat >files <<'FILES'
dir /dev 755 0 0
nod /dev/console 600 0 0 c 5 1
dir /tmp 1777 0 0
dir /sys 755 0 0
dir /proc 755 0 0
dir /bin 755 0 0
dir /lib 755 0 0
dir /lib64 755 0 0
file /lib/ld-linux-aarch64.so.1 /usr/lib/ld-linux-aarch64.so.1 755 0 0
file /bin/bash /usr/bin/bash 755 0 0
file /bin/base64 /usr/bin/base64 755 0 0
file /bin/sleep /usr/bin/sleep 755 0 0
file /bin/mount /usr/bin/mount 755 0 0
file /init init 755 0 0
FILES
if (( $# == 2 ));then
    printf "%s\n" "$2" >argument
    echo "file /argument argument 644 0 0" >>files
fi
printf 'file /fixture %s 755 0 0\n' "$testbin" >>files
for lib in libasan.so.8 libblkid.so.1 libc.so.6 libgcc_s.so.1 libm.so.6 libmount.so.1 \
    libpcre2-8.so.0 libresolv.so.2 libselinux.so.1 libstdc++.so.6 libsystemd.so.0 libtinfo.so.6 libubsan.so.1;do
    printf 'file /lib64/%s /usr/lib64/%s 755 0 0\n' "$lib" "$lib" >>files
done
gen_init_cpio files >guest.cpio
qemu-system-aarch64 -machine virt -cpu max -smp 2 -m 1G -nodefaults -nographic -monitor none \
    -serial stdio -nic none -no-reboot -kernel /opt/pc/fixture.Image -initrd guest.cpio \
    -append 'console=ttyAMA0 rdinit=/init panic=1 quiet' </dev/null >serial 2>&1 &
guest=$!
while kill -0 "$guest" 2>/dev/null && ! grep -aq 'UKE_FIXTURE_END=' serial; do
    (( SECONDS < 120 ))
    sleep 0.2
done
tr -d '\r' <serial >console
grep -axq 'UKE_FIXTURE_START' console
grep -axq 'UKE_FIXTURE_END=0' console
sed -n '/^UKE_FIXTURE_START$/,/^UKE_FIXTURE_END=0$/{ /^UKE_FIXTURE_/!p; }' console | base64 -d
touch "done"
