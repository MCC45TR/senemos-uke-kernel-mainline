#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Cross-build accelerators for the private AArch64 Fedora worker only.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 1 && $(uname -m) == x86_64 && ! -e $1 ]]
dest=$1
prefix=/opt/pc
mkdir -p "$dest"/{bin,lib,tools}
[[ $(clang -dumpversion) == 23.1.7 ]]
patcher=$(command -v patchelf)
stage() {
    local path name soname file
    path=$(type -P "$1")
    name=$2
    cp -L -- "$path" "$dest/$name"
    ldd "$path" > "$dest/dependencies"
    if grep -q 'not found' "$dest/dependencies"; then exit 1; fi
    while read -r soname file; do
        [[ $soname != */* && $file == /* ]]
        if [[ -f $dest/lib/$soname ]]; then
            [[ $file -ef $dest/lib/$soname ]] || cmp -s "$file" "$dest/lib/$soname" || exit 1
        else
            cp -L "$file" "$dest/lib/$soname"
        fi
    done < <(awk '$2=="=>" && $3~/^\// {print $1,$3}' "$dest/dependencies")
    "$patcher" --set-interpreter "$prefix/lib/ld-linux-x86-64.so.2" \
        --force-rpath --set-rpath "$prefix/lib" "$dest/$name"
}
cp -L /lib64/ld-linux-x86-64.so.2 "$dest/lib/"
for tool in bash make ld.lld llvm-ar llvm-objcopy llvm-objdump llvm-nm llvm-readobj \
        llvm-size llvm-strings tar xz gzip zstd jq sha256sum awk grep sed git od readelf cat chmod ln cmp find cut readlink \
        cp mktemp wc mkdir tr dirname basename mv rm sort touch head tail install diff \
        xargs realpath stat tee uniq paste seq sleep date du patch; do
    stage "$tool" "bin/$tool"
done
ln -s llvm-ar "$dest/bin/llvm-ranlib"
ln -s llvm-readobj "$dest/bin/llvm-readelf"
ln -s llvm-objcopy "$dest/bin/llvm-strip"
ln -s xz "$dest/bin/unxz"
ln -s gzip "$dest/bin/gunzip"
ln -s zstd "$dest/bin/unzstd"
stage clang tools/clang
stage rustfmt bin/rustfmt
# Kbuild links proc macros with HOSTCC. Only these explicit host tools
# see the x86_64 standard library. Other Rust calls remain ARM64.
stage rustc bin/pc-kbuild-rustc
stage rpm tools/pc-rpm
stage rpmbuild tools/pc-rpmbuild
stage rpmspec tools/pc-rpmspec
# Only the initramfs owner and license lookups may use the PC reader. Use the worker's
# read-only database, path resolution and mount namespace for both readers.
cat >"$dest/bin/rpm" <<'RPM'
#!/opt/pc/bin/bash
if [[ ${SENEMOS_NATIVE_OWNERS:-0} == 1 && $# == 4 && $1 == -qf &&
      $2 == --qf && $3 == '%{NAME}\n' && $4 == /* ]]; then
    exec /opt/pc/tools/pc-rpm "$@"
fi
if [[ ${SENEMOS_NATIVE_OWNERS:-0} == 1 && $1 == -q &&
      ${!#} =~ ^[a-zA-Z0-9_+][a-zA-Z0-9_+.-]*$ ]]; then
    if [[ $# == 3 && $2 == --licensefiles ]] ||
       [[ $# == 4 && $2 == --qf &&
          $3 == '%{NAME}\t%{VERSION}-%{RELEASE}\t%{ARCH}\t%{SOURCERPM}\t%{LICENSE}\n' ]]; then
        exec /opt/pc/tools/pc-rpm "$@"
    fi
fi
exec /usr/bin/rpm "$@"
RPM
chmod 755 "$dest/bin/rpm"
stage bindgen bin/pc-bindgen-real
cp -L "$LIBCLANG_PATH/libclang.so.23.1" "$dest/lib/libclang.so.23.1"
cat >"$dest/bin/pc-bindgen" <<'BINDGEN'
#!/opt/pc/bin/bash
export LIBCLANG_PATH=/opt/pc/lib
exec /opt/pc/bin/pc-bindgen-real "$@"
BINDGEN
chmod 755 "$dest/bin/pc-bindgen"
rustroot=$(rustc --print sysroot)
mkdir -p "$dest/lib/rustlib"
cp -a "$rustroot/lib/rustlib/x86_64-unknown-linux-gnu" "$dest/lib/rustlib/"
guest=$(realpath -e "$SENEMOS_HOST_SDK/../test-guest")
(cd "$guest";sha256sum --strict --quiet -c SHA256SUMS)
LD_LIBRARY_PATH="$SENEMOS_VM_ROOT/usr/lib64:${LD_LIBRARY_PATH:-}" \
    stage "$SENEMOS_VM_ROOT/usr/bin/qemu-system-aarch64" bin/qemu-system-aarch64
stage "$guest/gen_init_cpio" bin/gen_init_cpio
install -m644 "$guest/Image" "$dest/fixture.Image"
install -m755 "$(dirname "$(realpath -e "$0")")/pc-sanitizer-guest.sh" "$dest/bin/pc-sanitizer-guest"
here=$(dirname "$(realpath -e "$0")")
# An ELF interpreter with PT_INTERP answers LD_TRACE_LOADED_OBJECTS itself.
# Keep the environment intact for the target loader, including in dracut.
rustc --edition 2024 -O -Dwarnings -C target-feature=+crt-static -C link-arg=-fuse-ld=lld \
    -L "native=$SENEMOS_HOST_SDK/lib64" "$here/pc-arm64-exec.rs" -o "$dest/tools/arm64-exec"
readelf -lW "$dest/tools/arm64-exec" >"$dest/launcher.headers"
if grep -qw INTERP "$dest/launcher.headers"; then
    echo "The ARM64 interpreter must be statically linked" >&2
    exit 1
fi
install -m755 "$SENEMOS_QEMU" "$dest/tools/qemu-aarch64-static"
# dracut-install can resolve unqualified tools through PATH. Keep the
# native host utilities outside the discovery path for the entire recipe.
cat >"$dest/bin/dracut" <<'DRACUT'
#!/opt/pc/bin/bash
# Resolve every command and shared object from the ARM64 userland.
export PATH=/usr/bin:/usr/sbin:/bin:/sbin
exec /usr/bin/dracut "$@"
DRACUT
chmod 755 "$dest/bin/dracut"
# LSan's thread snapshot requires ptrace, unavailable to user-mode QEMU.
# Host-only sanitizer fixtures use native compilers, headers and runtimes.
gccdir=$(dirname "$(gcc -print-file-name=crtbegin.o)")
sdk=$dest/sdk
mkdir -p "$sdk/usr/lib/gcc" "$sdk/usr/lib64" "$dest/gcc" "$sdk/clang/lib"
cp -a /usr/include "$sdk/usr/"
cp -a "$SENEMOS_HOST_SDK/include/." "$sdk/usr/include/"
cp -L "$SENEMOS_HOST_SDK"/lib64/{libfdt,libasound}.so* "$sdk/usr/lib64/"
cp -L "$SENEMOS_HOST_SDK"/lib64/{libfdt.so.1,libasound.so.2} "$dest/lib/"
cp -L /usr/lib64/{libcrypto.so*,libz.so*} "$sdk/usr/lib64/"
cp -L /usr/lib64/{libcrypto.so.4,libz.so.1} "$dest/lib/"
cp -a --parents "$gccdir" "$sdk/"
ln -s usr/lib64 "$sdk/lib64"
cp -L /usr/lib64/{*crt*.o,libc_nonshared.a,libresolv.so*,libatomic.so*,libc.so*,libm.so*,libmvec.so*,libutil.a,libdl.a,libpthread.a,librt.a,libasan.so*,libubsan.so*,libgcc_s.so*,libstdc++.so.6*,ld-linux-x86-64.so.2} "$sdk/usr/lib64/"
cp -L /usr/lib64/{libasan.so.8,libubsan.so.1,libresolv.so.2,libatomic.so.1} "$dest/lib/"
cp -r "$SENEMOS_COMPILER_RT/lib/x86_64-redhat-linux-gnu" "$sdk/clang/lib/"
ln -s /usr/lib/clang/23/include "$sdk/clang/include"
stage gcc tools/gcc
stage g++ tools/g++
stage "$(gcc -print-prog-name=cc1plus)" gcc/cc1plus
stage "$(gcc -print-prog-name=cc1)" gcc/cc1
stage "$(gcc -print-prog-name=collect2)" gcc/collect2
stage as gcc/as
ln -s ../bin/ld.lld "$dest/gcc/ld.lld"
cat >"$dest/bin/clang" <<'CC'
#!/opt/pc/bin/bash
set -eu
compiler=${0##*/}
mode=()
if [[ $compiler == clang++ ]];then mode=(--driver-mode=g++);fi
if [[ $compiler == cc ]];then compiler=gcc;fi
if [[ $compiler == c++ ]];then compiler=g++;fi
# Standalone GCC unit-test executables built from test inputs in mktemp
# directories run on the PC. Keep objects, static binaries, explicit target
# flags and the full product toolchain on AArch64.
native=0
if [[ $compiler == pc-host-clang ]];then compiler=clang; native=1;fi
if [[ $compiler == gcc || $compiler == g++ ]];then
    test_input=0 test_output=0 skip=0 previous=
    for arg;do
        case $arg in
            -c|-E|-S|-static*|-shared|-m*|--target*|-target|-nostdlib|-ffreestanding|*.o|*.a) skip=1 ;;
            */tests/*.c|*/tests/*.cpp|/tmp/tmp.*/*.c|/tmp/tmp.*/*.cpp) test_input=1 ;;
        esac
        if [[ $previous == -o && $arg == /tmp/tmp.*/* ]];then test_output=1;fi
        previous=$arg
    done
    if (( test_input && test_output && !skip ));then native=1;fi
fi
if [[ " $* " == *" -fsanitize="* ]];then
    for arg;do
        case $arg in -fsanitize=*) case ",${arg#*=}," in *,address,*|*,leak,*) native=1;;esac ;; esac
    done
fi
# Select the compiler by the destination of -o, even if a source follows it.
# These checks inspect ELF headers or rely on the target stdbuf library.
output= previous=
for arg; do
    if [[ $previous == -o ]];then output=$arg;fi
    previous=$arg
done
case $output in
    */check|*/legacy-check|*/rescue-check|*/reporter)
        # Each test is invoked with its own bash script in the worker.
        while IFS= read -r -d '' script;do
            case ${script##*/} in
                check-flash-thermal-unwind.sh|\
                native-abm734.sh|native-super-root734.sh|native-display-handoff734.sh|\
                native-camera-parent734.sh|native-camera-odd734.sh|native-camera-rom-report734.sh|\
                native-phy-power734.sh|native-camss-lite734.sh|native-csid-stream734.sh|\
                native-csid-irq734.sh|camcc-crm-native.sh|camcc-crm-startup.sh|camcc-crm-floor.sh|camcc-crm-owner.sh)
                    native=0;break ;;
            esac
        done <"/proc/$PPID/cmdline" ;;
esac
# This test is explicitly ARM64-only. Run the sanitized program inside a
# full guest so the sanitizer can inspect threads through the guest kernel.
if [[ $compiler == *++ && " $* " == *"/qtee-tpm-info-core.cpp "* ]];then
    native=0
fi
if (( native ));then
    pc=/opt/pc
    common=(--sysroot="$pc/sdk")
    case " $* " in
        *" -c "*|*" -S "*|*" -E "*|*" -fsyntax-only "*|*" -M "*|*" -MM "*) ;;
        *) common+=(-fuse-ld=lld "-Wl,--dynamic-linker=$pc/lib/ld-linux-x86-64.so.2"
                     "-Wl,--disable-new-dtags,-rpath,$pc/lib") ;;
    esac
    if [[ $compiler == *++ ]];then
        common+=(-isystem "$pc/sdk/usr/include/c++/16" -isystem "$pc/sdk/usr/include/c++/16/x86_64-redhat-linux")
    fi
    case $compiler in
        gcc|g++) exec "$pc/tools/$compiler" -fno-use-linker-plugin -B"$pc/gcc/" -B"$pc/sdk/usr/lib/gcc/x86_64-redhat-linux/16/" \
            "${common[@]}" "$@" ;;
        clang|clang++) exec "$pc/tools/clang" "${mode[@]}" --target=x86_64-redhat-linux-gnu \
            --gcc-install-dir="$pc/sdk/usr/lib/gcc/x86_64-redhat-linux/16" -resource-dir="$pc/sdk/clang" \
            "${common[@]}" "$@" ;;
    esac
fi
case $compiler in
    gcc|g++) exec /usr/bin/"$compiler" "$@" ;;
    clang|clang++) exec /opt/pc/tools/clang "${mode[@]}" --target=aarch64-redhat-linux-gnu --sysroot=/ \
             --gcc-install-dir=/usr/lib/gcc/aarch64-redhat-linux/16 -resource-dir=/usr/lib/clang/23 "$@" ;;
    *) exit 2 ;;
esac
CC
chmod 755 "$dest/bin/clang"
ln -s clang "$dest/bin/gcc"
ln -s clang "$dest/bin/cc"
ln -s clang "$dest/bin/pc-host-clang"
for tool in g++ c++ clang++; do ln -s clang "$dest/bin/$tool"; done
chmod -R a+rX "$dest"
