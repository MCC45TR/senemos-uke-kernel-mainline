#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Build only. One private scratch tree and one replaceable local result.
set -Eeuo pipefail
export LC_ALL=C
umask 077
die() { printf '%s\n' "$*" >&2; exit 1; }
[[ ($# == 3 || $# == 4) && $(uname -m) == x86_64 && $EUID != 0 ]] ||
    die "Usage: $0 PREPARED_LINUX_TREE CONFIG STATE_PARENT [--rpm-only | --image-only | --status]"
mode=${4:-build}
case "$mode" in
    build|--rpm-only|--image-only|--status) ;;
    *) die "Expected --rpm-only, --image-only, --status or no option" ;;
esac
here=$(dirname "$(realpath -e "$0")")
parent=$(realpath -e -- "$3")
[[ -d $parent && -O $parent && $parent != / ]] || die 'Invalid state parent'
state=$parent/.senemos-arm64
if [[ $mode == build || $mode == --rpm-only ]]; then
    for tool in rpmbuild rpm rpmsign rpmkeys rpm2cpio cpio gpg gpgconf zstd tar; do
        command -v "$tool" >/dev/null || die "Missing $tool"
    done
fi
prepare_kernel() {
    src=$(realpath -e -- "$1")
    config=$(realpath -e -- "$2")
    [[ -s $config && -f $config ]] || die 'Invalid configuration'
    [[ $src != "$state" && $src != "$state/"* && $config != "$state/"* ]] || die 'Input inside output'
    [[ -s $src/scripts/Makefile.build && -s $src/arch/arm64/boot/dts/qcom/sm7675-xiaomi-uke.dts &&
       ! -e $src/.config && ! -e $src/include/config ]] || die 'An out-of-tree ready Uke Linux source is required'
    available=$(nproc)
    jobs=${JOBS:-$((available < 32 ? available : 32))}
    [[ $jobs =~ ^[1-9][0-9]?$ && $jobs -le 32 ]] || die 'JOBS must be 1 to 32'
    for tool in make clang clang++ ld.lld llvm-ar llvm-nm llvm-objcopy llvm-strip llvm-readelf \
        rustc bindgen gcc bc flex bison openssl perl zstd tar flock setsid findmnt; do
        command -v "$tool" >/dev/null || die "Missing $tool"
    done
    unset KBUILD_OUTPUT KBUILD_EXTMOD KBUILD_EXTMOD_OUTPUT KCONFIG_CONFIG MAKEFLAGS MFLAGS KERNELRELEASE \
        INSTALL_MOD_PATH INSTALL_PATH CROSS_COMPILE CC CXX CFLAGS LDFLAGS KCFLAGS KCPPFLAGS
    export ARCH=arm64 LLVM=1 LLVM_IAS=1 LOCALVERSION=-uke-local
    export KRUSTFLAGS=-Dwarnings HOSTRUSTFLAGS=-Dwarnings
    export KBUILD_BUILD_USER=senemos KBUILD_BUILD_HOST=pc KBUILD_BUILD_VERSION=1
    export CCACHE_DISABLE=1
    [[ $(make -s --no-print-directory -C "$src" kernelversion) == 7.3.9 ]] || die 'Expected Linux 7.3.9'
}
if [[ $mode == build || $mode == --image-only ]]; then prepare_kernel "$1" "$2"; fi
tag=senemos-private-arm64-v1
if mkdir -m700 -- "$state" 2>/dev/null; then
    printf '%s\n' "$tag" >"$state/.owner"
fi
owned() {
    [[ -d $1 && ! -L $1 && -O $1 && $(stat -c %a "$1") == 700 && -f $1/.owner &&
        ! -L $1/.owner && -O $1/.owner && $(<"$1/.owner") == "$tag" ]]
}
owned "$state" || die 'Refusing unowned build directory'
exec 9<"$state"
flock -n 9 || die 'A build is active'
cd "$state"
check_owned() {
    [[ $1 == work || $1 == latest || $1 == latest/rpms ]] || exit 2
    if [[ -e $1 || -L $1 ]]; then
        owned "$1" || die "Refusing unexpected $1 directory"
        local target mounts
        mounts=$(findmnt -rno TARGET) || die 'Cannot check mount points'
        while IFS= read -r target; do
            printf -v target '%b' "$target"
            [[ $target != "$PWD/$1" && $target != "$PWD/$1/"* ]] || die "Mount below $1"
        done <<<"$mounts"
    fi
}
remove_owned() {
    check_owned "$1"
    if [[ -d $1 ]]; then rm -rf --one-file-system -- "$1"; fi
}
free_kib() { df -Pk . | awk 'NR==2 {print $4}'; }
check_owned latest
if [[ -d latest ]]; then check_owned latest/rpms; fi
# Keep one counter per Linux base, independent of the COPR allocator.
# The published pair is authoritative if interrupted between the atomic
# directory exchange and writing the small persistent counter.
version=7.3.9
counter=last-rpm-$version
last=0
for record in "$counter" latest/rpms/REVISION; do
    # A successful build of another base cannot advance this counter.
    if [[ $record == latest/rpms/REVISION && -e $record ]]; then
        [[ -f latest/kernel.release && ! -L latest/kernel.release && -O latest/kernel.release ]] ||
            die "Missing or unsafe development ABI"
        previous_abi=$(<latest/kernel.release)
        [[ $previous_abi =~ ^7[.]3[.][0-9]+-uke-local$ ]] || die "Unexpected development ABI"
        [[ $previous_abi == "$version-uke-local" ]] || continue
    fi
    if [[ -e $record || -L $record ]]; then
        [[ -f $record && -O $record && ! -L $record ]] || die "Unsafe $record"
        number=$(<"$record")
        [[ $number =~ ^[1-9][0-9]{0,8}$ ]] || die "Invalid revision in $record"
        if (( number > last )); then last=$number; fi
    fi
done
(( last < 999999999 )) || die 'Local RPM revision exhausted'
revision=$((last + 1))
if [[ $mode == --status ]]; then
    if (( last )); then printf 'Last: %s-%s\n' "$version" "$last"; else echo 'Last: none'; fi
    printf 'Next: %s-%s\n' "$version" "$revision"
    exit 0
fi
remove_owned work
bash "$here/pc-cache.sh" before
if [[ $mode == --rpm-only ]]; then
    owned latest || die 'No completed local build'
    (( $(free_kib) >= 25*1024*1024 )) || die 'Need 1 GiB for packaging and a 24 GiB reserve'
    df -Pi . | awk 'NR==2 && $2>0 && $4<10000 {exit 1}' || die 'Insufficient inodes'
else
    (( $(free_kib) >= 32*1024*1024 )) || die 'Need 8 GiB build space and a 24 GiB reserve'
    df -Pi . | awk 'NR==2 && $2>0 && $4<150000 {exit 1}' || die 'Insufficient inodes'
    awk '/^MemAvailable:/ {ok=$2>8388608} END{exit !ok}' /proc/meminfo || die 'Need 8 GiB available memory'
fi
mkdir -m700 work
printf '%s\n' "$tag" >work/.owner
child=
cleanup() {
    local status=$?
    trap - EXIT HUP INT TERM
    if [[ -n $child ]]; then kill -TERM -- "-$child" 2>/dev/null || :; wait "$child" || :; fi
    remove_owned work
    bash "$here/pc-cache.sh" after || status=1
    exit "$status"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM HUP
mkdir -m700 work/{obj,tmp,result}
cp work/.owner work/result/
export TMPDIR=$state/work/tmp
save_revision() {
    printf '%s\n' "$1" >work/revision
    mv -T work/revision "$counter"
}
# Preserve a recovered counter even if an image-only build replaces latest.
if (( last )) && [[ ! -f $counter || $(<"$counter") != "$last" ]]; then save_revision "$last"; fi
package_kernel() {
    local started=$SECONDS
    printf 'Packaging local RPMs %s-%s\n' "$version" "$revision"
    env -u LD_LIBRARY_PATH bash "$here/pc-arm64-rpm.sh" "$state" "$1" "$revision"
    (( $(free_kib) > 24*1024*1024 )) || die 'Disk reserve reached'
    printf 'UKE_BUILD_STAGE rpm_package elapsed_s=%d\n' "$((SECONDS - started))"
}
publish() {
    check_owned "$2"
    if [[ -d $2 ]]; then
        mv --exchange --no-copy -T "$1" "$2"
    else
        mv -T "$1" "$2"
    fi
    if [[ $mode != --image-only ]]; then save_revision "$revision"; fi
}
if [[ $mode == --rpm-only ]]; then
    package_kernel "$state/latest"
    publish work/rpms latest/rpms
    printf '%s\n' "$state"/latest/rpms/*.rpm
    exit 0
fi
out=$state/work/obj
result=$state/work/result
# Kbuild tracks source and header dependencies in the same absolute O= path.
# Keep a single reusable object tree, disposable on any error.
cache=${XDG_CACHE_HOME:-$HOME/.cache}/uke-build
objects=$cache/senemos-objects-v1
reuse=off
if [[ ${SENEMOS_INCREMENTAL:-0} == 1 && -d $cache && -O $cache && ! -L $cache &&
      $(stat -c %d "$cache") == "$(stat -c %d "$state")" ]]; then
    exec 7<"$cache"
    flock -xn 7 || die 'Shared kernel cache is busy'
    identity=$({
        printf '%s\n' "$state" "$src" "$PATH" "${RUST_LIB_SRC:-}" "${LD_LIBRARY_PATH:-}"
        stat -Lc '%d:%i' "$src"
        sha256sum "$config" "$0"
        for tool in clang rustc ld.lld bindgen llvm-ar gcc; do
            stat -Lc '%n %i %s %y' "$(command -v "$tool")"
            "$tool" --version
        done
    } | sha256sum | cut -d' ' -f1)
    reuse=cold
    if [[ -e $objects || -L $objects ]]; then
        owned "$objects" && [[ -f $objects/.senemos-key && ! -L $objects/.senemos-key ]] ||
            die 'Refusing unexpected kernel cache'
        mv --no-copy -T "$objects" "$out"
        if [[ $(<"$out/.senemos-key") == "$identity" && -f $out/.config ]]; then
            reuse=warm
        else
            mv -T "$out" work/stale
            mkdir -m700 "$out"
        fi
    fi
fi
printf 'UKE_BUILD_OBJECTS %s\n' "$reuse"
if [[ $reuse != warm ]]; then
    cp -- "$config" "$out/.config"
    # Development builds never embed a previous build's initramfs.
    bash "$src/scripts/config" --file "$out/.config" --set-str INITRAMFS_SOURCE ''
fi
build=(make -s --no-print-directory -C "$src" O="$out" -j"$jobs")
"${build[@]}" olddefconfig
for flag in ARM64 ARCH_QCOM MODULES MODULE_SIG_FORCE MODULE_SIG_ALL RUST; do
    grep -Fxq "CONFIG_$flag=y" "$out/.config" || die "Missing $flag"
done
"${build[@]}" rustavailable
release=$("${build[@]}" kernelrelease)
[[ $release == 7.3.9-uke-local ]] || die "Unexpected ABI $release"
printf 'Building %s with %s jobs from %s\n' "$release" "$jobs" "$src"
started=$SECONDS
printf 'UKE_BUILD_STAGE prepare elapsed_s=%d\n' "$started"
setsid "${build[@]}" Image modules qcom/sm7675-xiaomi-uke.dtb &
child=$!
while kill -0 "$child" 2>/dev/null; do
    (( $(free_kib) > 24*1024*1024 )) || die 'Disk reserve reached'
    sleep 1
done
wait "$child"
child=
printf 'UKE_BUILD_STAGE kernel_compile elapsed_s=%d jobs=%d\n' "$((SECONDS - started))" "$jobs"
started=$SECONDS
llvm-readelf -h "$out/vmlinux" | grep -E 'Machine:.*AArch64'
"${build[@]}" modules_install INSTALL_MOD_PATH="$state/work/modules" INSTALL_MOD_STRIP=1 DEPMOD=true
mods=$state/work/modules/lib/modules/$release
find "$mods" -maxdepth 1 -type l \( -name build -o -name source \) -delete
[[ -n $(find "$mods/kernel" -name '*.ko*' -print -quit) ]] || die 'No modules built'
tar -C "$state/work/modules" -cf - lib | zstd -T"$jobs" -3 -q >"$result/modules.tar.zst"
cp "$out/arch/arm64/boot/Image" "$out/arch/arm64/boot/dts/qcom/sm7675-xiaomi-uke.dtb" \
    "$out/System.map" "$out/Module.symvers" "$out/certs/signing_key.x509" "$result/"
cp "$out/.config" "$result/config"
printf '%s\n' "$release" >"$result/kernel.release"
(cd "$result"; sha256sum Image sm7675-xiaomi-uke.dtb System.map Module.symvers config kernel.release modules.tar.zst signing_key.x509 >SHA256SUMS)
printf 'UKE_BUILD_STAGE module_install_compress elapsed_s=%d\n' "$((SECONDS - started))"
if [[ $mode != --image-only ]]; then
    package_kernel "$result"
    mv -T work/rpms work/result/rpms
fi
publish work/result latest
if [[ $reuse != off ]]; then
    # Do not retain the private module signing key across builds.
    rm -f -- "$out/certs/signing_key.pem"
    cp work/.owner "$out/"
    printf '%s\n' "$identity" >"$out/.senemos-key"
    size=$(du -skx -- "$out" | cut -f1)
    if bash "$here/pc-cache.sh" before "$size"; then
        mv --no-copy -T "$out" "$objects"
        printf 'UKE_BUILD_CACHE stored_kib=%s\n' "$size"
    fi
fi
if [[ $mode != --image-only ]]; then printf '%s\n' "$state"/latest/rpms/*.rpm; fi
printf 'Development output only. %s/latest (%s, %ss)\n' "$state" "$(du -sh latest | cut -f1)" "$SECONDS"
