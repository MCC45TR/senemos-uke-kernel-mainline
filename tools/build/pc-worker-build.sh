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
# Compare target metadata, license flags and all file owners before
# accelerating the three boot archive queries against the same database.
check_owners() {
    local reader=$1
    "$reader" -qa --qf '%{NAME}\t%{VERSION}-%{RELEASE}\t%{ARCH}\t%{SOURCERPM}\t%{LICENSE}\n[%{FILENAMES}\t%{=NAME}\t%{FILEFLAGS}\n]' | LC_ALL=C sort
}
hostrpm=/opt/pc/tools/pc-rpm
if [[ $("$hostrpm" --eval '%{_dbpath}') == "$(/usr/bin/rpm --eval '%{_dbpath}')" ]] &&
    check_owners /usr/bin/rpm >target.owners && [[ -s target.owners ]] &&
    check_owners "$hostrpm" | cmp -s - target.owners &&
    [[ $("$hostrpm" -qf --qf '%{NAME}\n' /bin/bash) == bash ]]; then
    export SENEMOS_NATIVE_OWNERS=1
    echo 'Verified native file ownership queries against the ARM64 RPM database'
else
    echo 'Using ARM64 RPM for file ownership queries' >&2
fi
rm -f target.owners
[[ $(whoami) == builder && $(id -gn) == builder ]]
rustfmt --version
[[ $(pc-kbuild-rustc --version) == "$(rustc --version)" ]]
[[ $(pc-bindgen --version) == "$(bindgen --version)" ]]
[[ -f $RUST_LIB_SRC/core/src/lib.rs ]]
# Keep regular tool invocations on ARM64. Exercise Kbuild overrides in make.
cat >host-probe.mk <<'MAKE'
all:
	$(HOSTCC) -Werror probe.c -o host-c
	$(HOSTRUSTC) $(HOSTRUSTFLAGS) -Clinker=$(HOSTCC) host.rs -o host-rust
	$(RUSTC) -Vv | grep -Fx "host: x86_64-unknown-linux-gnu"
	$(BINDGEN) --no-layout-tests arm.h -o arm.rs -- --target=aarch64-linux-gnu
MAKE
echo "fn main() {}" >host.rs
printf "#ifndef __aarch64__\n#error Wrong bindgen target\n#endif\nstruct value { int v; };\n" >arm.h
make -sf host-probe.mk
grep -Fxq "pub struct value {" arm.rs
for exe in host-c host-rust; do
    llvm-readelf -h "$exe" |grep -F X86-64
    "./$exe"
done
printf 'struct format_probe { int field; };\n' >probe.h
bindgen --no-layout-tests probe.h -o probe.rs 2>bindgen.log || { cat bindgen.log >&2; exit 1; }
if [[ -s bindgen.log ]];then cat bindgen.log >&2;exit 1;fi
rustfmt --edition 2021 --check probe.rs
grep -Fxq 'pub struct format_probe {' probe.rs
family=senemos-uke-linux-kernel-mainline-unstable
if [[ -f /builddir/build/SPECS/senemos-uke-linux-kernel-mainline-dev.spec ]]; then
    family=senemos-uke-linux-kernel-mainline-dev
fi
# The historical whole-config digest includes the exact initramfs path.
top=/builddir/build
spec=$top/SPECS/$family.spec
evr=$(<evr)
[[ $evr =~ ^7[.]3[.][89]-[1-9][0-9]*[.]fc46$ ]]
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
# Use the workstation RPM engine only after the Fedora target and host
# agree on the expanded spec, package arches and dependency constraints.
# Keep target macros, build dependencies, tests and payload checks intact.
builder=(/usr/bin/rpmbuild)
hostspec=/opt/pc/tools/pc-rpmspec
hostbuild=/opt/pc/tools/pc-rpmbuild
if [[ ${SENEMOS_NATIVE_OWNERS:-0} == 1 && -x $hostspec && -x $hostbuild ]] &&
    llvm-readelf -h "$hostbuild" | grep -F 'X86-64' &&
    "$hostspec" --target aarch64 --define "_topdir $top" -P "$spec" >host.spec &&
    cmp -s expanded.spec host.spec &&
    "$hostspec" --target aarch64 --define "_topdir $top" -q --rpms \
        --qf 'package %{NAME}-%{VERSION}-%{RELEASE}.%{ARCH}\n[%{REQUIRENAME} %{REQUIREFLAGS:depflags} %{REQUIREVERSION}\n]' \
        "$spec" >host.recipe && cmp -s recipe host.recipe; then
    builder=("$hostbuild" --target aarch64)
    echo "UKE_BUILD_STAGE rpm_engine host=x86_64 target=aarch64"
else
    echo "UKE_BUILD_STAGE rpm_engine host=aarch64 target=aarch64" >&2
fi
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
    # Exercise packaging, ELF dependency generation and extraction on both
    # engines. Compare contents and target metadata independently of NVR time.
    for query in --licensefiles --qf; do
        query_args=(-q "$query")
        if [[ $query == --qf ]]; then
            query_args+=('%{NAME}\t%{VERSION}-%{RELEASE}\t%{ARCH}\t%{SOURCERPM}\t%{LICENSE}\n')
        fi
        /usr/bin/rpm "${query_args[@]}" bash >target.licenses
        [[ -s target.licenses ]]
        rpm "${query_args[@]}" bash | cmp - target.licenses
    done
    cat >cross.spec <<'SPEC'
%global _binary_payload w5T4.zstdio
%global debug_package %{nil}
%global _build_id_links none
%global __os_install_post %{nil}
Name: senemos-pc-rpm-probe
Version: 1
Release: 1%{?dist}
License: GPL-2.0-only
Summary: Isolated ARM64 packaging probe
BuildRequires: bash
ExclusiveArch: aarch64
%description
Verify target architecture, dependency extraction and RPM payload.
%prep
test "$(uname -m)" = aarch64
%install
install -Dm755 /usr/bin/bash %{buildroot}/usr/libexec/pc-probe/bash
%check
cmp /usr/bin/bash %{buildroot}/usr/libexec/pc-probe/bash
%files
/usr/libexec/pc-probe/bash
SPEC
    for mode in target selected; do
        pack=(/usr/bin/rpmbuild)
        if [[ $mode == selected ]]; then pack=("${builder[@]}"); fi
        dir=/builddir/rpm-probe-$mode
        start=$SECONDS
        "${pack[@]}" -bb --quiet --define "_topdir $dir" --define '_buildshell /opt/pc/bin/bash' \
            --define '_buildhost senemos-pc' cross.spec
        pkg=$dir/RPMS/aarch64/senemos-pc-rpm-probe-1-1.fc46.aarch64.rpm
        /usr/bin/rpm -qp --qf '%{NAME} %{EVR} %{ARCH}\n[%{FILENAMES} %{FILEDIGESTS} %{FILEMODES}\n][%{REQUIRENAME} %{REQUIREFLAGS} %{REQUIREVERSION}\n][%{PROVIDENAME} %{PROVIDEFLAGS} %{PROVIDEVERSION}\n]' "$pkg" >"$dir.tags"
        grep -Fxq 'senemos-pc-rpm-probe 1-1.fc46 aarch64' "$dir.tags"
        grep -Fq 'ld-linux-aarch64.so.1' "$dir.tags"
        rpm2cpio "$pkg" | cpio --quiet -i --to-stdout './usr/libexec/pc-probe/bash' | cmp - /usr/bin/bash
        echo "UKE_BUILD_STAGE rpm_probe engine=$mode elapsed_s=$((SECONDS-start))"
    done
    cmp rpm-probe-target.tags rpm-probe-selected.tags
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
prep=()
if [[ -f /builddir/pc-rpm-prep.sh ]]; then
    prep=(--define '__spec_prep_cmd /opt/pc/bin/bash /builddir/pc-rpm-prep.sh')
fi
stage=-bb
if [[ -f prep-only ]]; then stage=-bp; fi
exec "${builder[@]}" "$stage" "${prep[@]}" --define "_topdir $top" --define '_buildshell /opt/pc/bin/bash' \
    --define "_smp_build_ncpus $1" --define "_smp_mflags -j$1" \
    "$spec" 2>&1 | awk '
        /^UKE_BUILD_STAGE package_checks elapsed_s=/ { start=systime() }
        { print; fflush() }
        END {
            if (start) printf "UKE_BUILD_STAGE rpm_output elapsed_s=%d\n", systime()-start
        }'
