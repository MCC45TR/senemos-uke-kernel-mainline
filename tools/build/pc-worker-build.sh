#!/opt/pc/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
cd /builddir
[[ $(uname -m) == aarch64 && $(id -u) == 1000 ]]
[[ $(rpm --eval '%{_arch} %{?dist}') == 'aarch64 .fc46' ]]
printf 'int main(void){return 0;}\n' >probe.c
clang -Werror -Wall probe.c -o probe
llvm-readelf -h probe |grep -F 'AArch64'
./probe
testdir=$(mktemp -d)
cp probe.c "$testdir/test.c"
gcc -Werror "$testdir/test.c" -o "$testdir/test"
llvm-readelf -h "$testdir/test" |grep -F X86-64
"$testdir/test"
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
