#!/opt/pc/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
cd /builddir
export KRUSTFLAGS=-Dwarnings HOSTRUSTFLAGS=-Dwarnings
[[ $(uname -m) == aarch64 && $(id -u) == 1000 ]]
[[ $(rpm --eval '%{_arch} %{?dist}') == 'aarch64 .fc46' ]]
printf 'int main(void){return 0;}\n' >probe.c
clang -Werror -Wall probe.c -o probe
llvm-readelf -h probe |grep -F 'AArch64'
./probe
# The host dispatcher must never supply dependencies to ARM64 dracut.
for binary in /usr/bin/bash /usr/bin/mount ./probe; do
    PATH=/usr/bin:/usr/sbin:/bin:/sbin /usr/bin/ldd "$binary" >target.ldd
    if ! grep -Fq /lib/ld-linux-aarch64.so.1 target.ldd ||
        grep -Eq "x86[-_]64|/opt/pc/|not found" target.ldd; then
        echo "Wrong dependency resolution for $binary" >&2
        cat target.ldd >&2
        exit 1
    fi
done
echo "ARM64 loader and library resolution passed"
testdir=$(mktemp -d)
cp probe.c "$testdir/test.c"
gcc -Werror "$testdir/test.c" -o "$testdir/test"
llvm-readelf -h "$testdir/test" |grep -F X86-64
"$testdir/test"
# Match the flash fixture including its option order and stdbuf preload.
cat >"$testdir/model.c" <<'C'
#include <stdio.h>
#include <stdio_ext.h>
int main(void) { return !__flbf(stdout); }
C
cat >"$testdir/check-flash-thermal-unwind.sh" <<'SH'
set -eu
cc -Wall -Wextra -Werror -O2 -fsanitize=undefined -fno-sanitize-recover=all -o "$1/check" "$1/model.c"
llvm-readelf -h "$1/check" |grep -F AArch64
stdbuf -oL "$1/check" 2>buffer.log || { cat buffer.log >&2;exit 1; }
if [[ -s buffer.log ]];then cat buffer.log >&2;exit 1;fi
SH
bash "$testdir/check-flash-thermal-unwind.sh" "$testdir"
echo 'Target stdbuf provided line buffering without host preload'
gcc -Werror -c "$testdir/test.c" -o "$testdir/test.o"
llvm-readelf -h "$testdir/test.o" |grep -F AArch64
[[ $(clang -dumpversion) == 23.1.7 ]]
rpm -q clang rust rust-src bindgen-cli dt-schema uke-plymonth
rpm -qf /usr/bin/rpmbuild
[[ $(whoami) == builder && $(id -gn) == builder ]]
rustfmt --version
printf 'struct format_probe { int field; };\n' >probe.h
bindgen --no-layout-tests probe.h -o probe.rs 2>bindgen.log || { cat bindgen.log >&2; exit 1; }
if [[ -s bindgen.log ]];then cat bindgen.log >&2;exit 1;fi
rustfmt --edition 2021 --check probe.rs
grep -Fxq 'pub struct format_probe {' probe.rs
family=senemos-uke-linux-kernel-mainline-unstable
# The historical whole-config digest includes the exact initramfs path.
top=/builddir/build
spec=$top/SPECS/$family.spec
evr=$(<evr)
[[ $evr =~ ^7[.]3[.]8-[1-9][0-9]*[.]fc46$ ]]
rpmspec --define "_topdir $top" -P "$spec" >expanded.spec
grep -Fq -- '--set-str INITRAMFS_SOURCE "/builddir/build/native-kernel-out/boot-initramfs.cpio.gz"' expanded.spec
rpmspec --define "_topdir $top" -q --rpms \
    --qf 'package %{NAME}-%{VERSION}-%{RELEASE}.%{ARCH}\n[%{REQUIRENAME} %{REQUIREFLAGS:depflags} %{REQUIREVERSION}\n]' \
    "$spec" >recipe
[[ $(grep -c '^package ' recipe) == 4 ]]
for suffix in '' -core -singleboot -devel;do
    arch=aarch64
    if [[ $suffix == -devel ]];then arch=noarch;fi
    expected="$family$suffix-$evr.$arch"
    grep -Fxq "package $expected" recipe
    if [[ $suffix == -core || $suffix == -devel ]];then
        awk -v pkg="$expected" -v dep="$family-deploy-control = $evr" '
            $1=="package" {selected=($2==pkg)}
            selected && $0==dep {found++}
            END {exit found!=1}' recipe || {
                echo "Missing exact deploy-control dependency in $expected" >&2;exit 1
            }
    fi
done
echo "Checked $evr package set and deploy-control dependencies"
for cc in gcc clang; do
    "$cc" -Werror -fsanitize=address,undefined -O1 -c probe.c -o probe.o
    "$cc" -Werror -fsanitize=address,undefined probe.o -lm -o probe-sanitize
    llvm-readelf -h probe-sanitize |grep -F X86-64
    ./probe-sanitize
done
printf "#include <libfdt.h>\n#include <vector>\nint main(){std::vector<int> v; v.push_back(1);return v[0]-1;}\n" >probe.cpp
for cc in g++ clang++; do
    "$cc" -std=c++20 -fsanitize=address,undefined probe.cpp -lfdt -lcrypto -o probe-cpp
    ASAN_OPTIONS=detect_leaks=1 ./probe-cpp
done
if [[ -f probe-only ]]; then
    bash ./test-pc-kbuild-rust.sh
    # Check both invocation paths used by the CAMSS source tests and keep
    # stdout byte-exact, including NUL and carriage return.
    cat >probe-args.c <<'C'
#include <stdio.h>
#include <string.h>
int main(int argc, char **argv)
{
    if (argc > 1)
        fwrite(argv[1], 1, strlen(argv[1]), stdout);
    fwrite("\n\0\r", 1, 3, stdout);
    return 0;
}
C
    /opt/pc/tools/clang --target=aarch64-redhat-linux-gnu --sysroot=/ \
        --gcc-install-dir=/usr/lib/gcc/aarch64-redhat-linux/16 -resource-dir=/usr/lib/clang/23 \
        -O1 -fsanitize=address,undefined probe-args.c -o "$testdir/check"
    timeout --kill-after=2s 20s "$testdir/check" >received
    printf '\n\0\r' |cmp - received
    for arg in --legacy --entries;do
        "$testdir/check" "$arg" >received
        printf '%s\n\0\r' "$arg" |cmp - received
    done
    echo 'ARM64 timed and direct calls preserved binary output'
    # A successful sanitized program alone cannot prove leak inspection ran.
    cat >probe-leak.cpp <<'CPP'
#include <cstdlib>
#ifndef __aarch64__
#error ARM64 guest required
#endif
__attribute__((noinline)) static void allocate() {
    auto ptr = static_cast<volatile char *>(std::malloc(257));
    ptr[0] = 11;
}
int main() { allocate(); return 0; }
CPP
    /opt/pc/tools/clang --driver-mode=g++ --target=aarch64-redhat-linux-gnu --sysroot=/ \
        --gcc-install-dir=/usr/lib/gcc/aarch64-redhat-linux/16 -resource-dir=/usr/lib/clang/23 \
        -O0 -fsanitize=address,undefined probe-leak.cpp -o bad-test
    if pc-sanitizer-guest "$PWD/bad-test" >bad-out 2>bad-err;then exit 1;fi
    grep -Fq 'LeakSanitizer: detected memory leaks' bad-err
    grep -Fq '257 byte(s) leaked' bad-err
    echo 'ARM64 guest rejected the deliberate 257-byte leak'
    if [[ -f build/SOURCES/uke-qtee-information.tar.xz ]];then
        tar -xJf build/SOURCES/uke-qtee-information.tar.xz
        for compiler in g++ clang++;do
            "$compiler" -std=c++20 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
                -fno-sanitize-recover=all -fno-omit-frame-pointer -Iqtee-information/src/security \
                "$PWD/qtee-information/tests/qtee-tpm-info-core.cpp" -o "$testdir/fixture"
            "$testdir/fixture" |jq -e '.same_production_core and .transport_doubled and
                .positive_types==3 and .refused_cases==23 and .all_owned_references_released and
                .no_automatic_retry and .previous_reply_cleared and (.firmware_called|not) and
                (.physical_tpm_qualified|not)' >/dev/null
            echo "ARM64 $compiler QTEE sanitizer guest passed without any firmware call"
        done
    fi
    if [[ -f build/SOURCES/uke-camera-full7346.tar.xz ]];then
        owner=camera-full7346/camera-owner734
        tar -xJf build/SOURCES/uke-camera-full7346.tar.xz "$owner"
        bash "$owner/tests/camcc-crm-native.sh" "$owner"
        echo "ARM64 camera clock test passed with both compilers and original deadlines"
    fi
    # Exercise the same PATH resolution that dracut-install uses for
    # unqualified commands, without building a kernel or touching host /boot.
    mkdir empty
    echo "Testing a kernel-free ARM64 archive as an unprivileged builder."
    echo "No installed modules or chrooted ldconfig cache are expected for this probe."
    dracut --conf /dev/null --confdir /builddir/empty --tmpdir /builddir \
        --no-hostonly --no-hostonly-cmdline --no-early-microcode --no-kernel --gzip \
        --omit 'network plymouth crypt systemd-cryptsetup syslog lvm mdraid btrfs i18n' \
        /builddir/probe.cpio.gz "${evr%.fc46}-unstable"
    gzip -cd probe.cpio.gz | cpio --quiet -it >archive
    for entry in bash cat grep;do grep -Fxq "usr/bin/$entry" archive;done
    if grep -F 'opt/pc/' archive;then exit 1;fi
    exit 0
fi
exec rpmbuild -bb --define "_topdir $top" --define '_buildshell /opt/pc/bin/bash' \
    --define "_smp_build_ncpus $1" --define "_smp_mflags -j$1" \
    "$spec"
