#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Replay a trusted runtime layer without changing the supplied tree.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ ( $# == 2 || $# == 3 ) && $EUID != 0 && $(uname -m) == x86_64 ]]
root=$(realpath -e -- "$1")
assets=$(realpath -e -- "$2")
here=$(dirname "$(realpath -e -- "$0")")
[[ -d $root ]]
if (( $# == 3 ));then
    [[ -f $assets && $3 =~ ^[0-9a-f]{64}$ ]] || {
        echo 'Supply the source RPM and its independent SHA-256 digest.' >&2
        exit 2
    }
elif [[ ! -d $assets || ! -s $assets/SHA256SUMS ]];then
    echo 'Supply an unpacked OSS directory or a source RPM with SHA-256.' >&2
    exit 2
fi
[[ -x $SENEMOS_QEMU && $SENEMOS_QEMU_SHA256 =~ ^[a-f0-9]{64}$ ]]
[[ $(sha256sum <"$SENEMOS_QEMU" |cut -d' ' -f1) == "$SENEMOS_QEMU_SHA256" ]]
[[ -s $SENEMOS_ARM64_ROOT/usr/lib64/libc.a ]]
[[ $(<"$SENEMOS_ARM64_ROOT/.senemos-ready") == "$(sha256sum <"$SENEMOS_ARM64_ROOT/usr/lib/sysimage/rpm/rpmdb.sqlite" |cut -d' ' -f1)" ]]
bash "$here/pc-cache.sh" before
work=$(mktemp -d -- "${TMPDIR:-/tmp}/senemos-oss.XXXXXXXX")
cleanup() {
    local rc=$?
    trap - EXIT
    cd / || exit 1
    find "$work" -xdev -depth -delete || rc=1
    bash "$here/pc-cache.sh" after || rc=1
    exit "$rc"
}
work=$(realpath -e "$work")
trap cleanup EXIT
df -Pk "$work" |awk 'NR==2 {exit $4 < 256*1024}'
df -Pi "$work" |awk 'NR==2 && $2 {exit $4 < 1024}'
if (( $# == 3 ));then
    name=uke-oss-runtime-738
    srpm=$assets
    [[ $(sha256sum <"$srpm" |cut -d' ' -f1) == "$3" ]] || {
        echo 'Source RPM digest mismatch' >&2
        exit 1
    }
    [[ $(rpm -qp --qf '%{NAME} %{ARCH} %{SOURCEPACKAGE} %{FILEDIGESTALGO}' "$srpm") == \
        'senemos-uke-linux-kernel-mainline-unstable aarch64 1 8' ]]
    expected=$(rpm -qp --qf '[%{FILENAMES}\t%{FILEDIGESTS}\n]' "$srpm" |
        awk -F '\t' -v f="$name.tar.xz" '$1==f {print $2}')
    [[ $expected =~ ^[a-f0-9]{64}$ ]]
    # Stream only the runtime archive. Never install the RPM or unpack the
    # kernel sources. Check the archive against its own source header.
    archive=$work/layer.tar.xz
    rpm2cpio "$srpm" |cpio --quiet -i --to-stdout "$name.tar.xz" "./$name.tar.xz" >"$archive"
    [[ $(sha256sum <"$archive" |cut -d' ' -f1) == "$expected" ]]
    tar -tJvf "$archive" --numeric-owner |awk -v dir="$name/" '
        $6==dir && /^d/ && NF==6 {dirs++; next}
        NF!=6 || !/^-/{exit 1}
        index($6,dir)!=1 || substr($6,length(dir)+1)!~/^[a-zA-Z0-9_-][a-zA-Z0-9_.-]*$/ {exit 1}
        seen[$6]++ {exit 1}
        END {if (dirs!=1) exit 1}'
    tar -xJf "$archive" --no-same-owner --no-same-permissions -C "$work"
    assets=$work/$name
    printf 'Verified source RPM %s and OSS archive %s\n' "$3" "$expected"
fi
(
    cd "$assets"
    sha256sum --quiet --strict -c SHA256SUMS
    { echo SHA256SUMS; cut -c67- SHA256SUMS; } |sort >"$work/expected"
    find . -mindepth 1 -type f -printf '%P\n' |sort |cmp - "$work/expected"
    [[ -z $(find . -mindepth 1 ! -type f -print -quit) ]]
)
# Read only files that contribute to this fixture, including the unmodified
# DRM helper and EVA reply layouts used by the function extractors.
cat "$assets"/{before,fixture}.sha256 >"$work/inputs"
cat >>"$work/inputs" <<'INPUTS'
ed20408517091c3814b6d503c2d96ab16c19a1c5adc855d0e7810d46d0927615  drivers/media/platform/qcom/uke-eva-vpu5.h
0bf7aabed0c60e30bd965f3aa74b782f1571a57049a42d80a1a5d62d68322757  drivers/gpu/drm/display/drm_dp_helper.c
7f7958ee96e2dcd2329ef53422b1801eb2ba0a2f47febdc42cfb808a45754c5f  include/drm/display/drm_dp.h
fa49d29e5510ccf4516724dd9d34666c23873467ee0d7e0c02bca870eeb0c132  include/drm/display/drm_dp_helper.h
INPUTS
mkdir "$work/tree"
cd "$root"
while read -r hash file;do
    [[ $hash =~ ^[a-f0-9]{64}$ && $file =~ ^[a-zA-Z0-9_-][a-zA-Z0-9_./-]*$ ]]
    [[ $file != *..* && -f $file && $(realpath -e -- "$file") == "$root/$file" ]]
    cp --parents -- "$file" "$work/tree/"
done <"$work/inputs"
cd "$work/tree"
sha256sum --quiet --strict -c "$work/inputs"
export GIT_CEILING_DIRECTORIES=$work
git apply --whitespace=error-all "$assets"/[0-9]*.patch
sha256sum --quiet --strict -c "$assets/after.sha256"
# Keep the sanitized host run. Also link each C fixture statically for
# AArch64 and run it with the pinned user-mode emulator, outside binfmt.
export UKE_FIXTURE_WORK=$work
cat >"$work/cc" <<'COMPILER'
#!/usr/bin/bash
set -Eeuo pipefail
gcc "$@"
args=()
while (( $# ));do
    case $1 in
        -o) shift; output=$1 ;;
        -fsanitize=*|-fno-sanitize-recover=*) ;;
        *) args+=("$1") ;;
    esac
    shift
done
name=${output##*/}
arm=$UKE_FIXTURE_WORK/test-arm64
clang --target=aarch64-redhat-linux --sysroot="$SENEMOS_ARM64_ROOT" \
    --gcc-install-dir="$SENEMOS_ARM64_ROOT/usr/lib/gcc/aarch64-redhat-linux/16" \
    -L"$SENEMOS_ARM64_ROOT/usr/lib64" -fuse-ld=lld -static "${args[@]}" -o "$arm"
readelf -h "$arm" |grep -Eq 'Machine: +AArch64$'
if readelf -l "$arm" |grep -w INTERP;then exit 1;fi
timeout 30 "$SENEMOS_QEMU" "$arm"
echo "$name" >>"$UKE_FIXTURE_WORK/passed"
COMPILER
chmod 700 "$work/cc"
CC="$work/cc" bash "$assets/check.sh" "$work/tree"
ufs=()
if [[ -f $assets/ufs-lu.c ]];then
    ufs=(ufs-lu)
fi
prime=()
if [[ -f $assets/prime.sh ]]; then
    prime=(prime)
fi
scanout=()
if [[ -f $assets/dpu-scanout.c ]]; then
    scanout=(dpu-scanout)
fi
iris=()
if [[ -f $assets/iris-check.sh ]]; then
    iris=(iris-queue iris-geometry)
fi
printf '%s\n' "${ufs[@]}" dp dp-jack dp-status "${scanout[@]}" gem "${prime[@]}" eva usb usb-link drain \
    "${iris[@]}" check adc touch stats charge pen game test test |
    cmp - "$work/passed"
# Build the same no_std detector, state machine and FFI with target libcore.
# Only the test harness uses the target standard library. A missing or
# mismatched Rust sysroot must not silently fall back to a host-only run.
mkdir "$work/camera"
cp -- drivers/media/common/{camera_demand.rs,kernel_ffi.rs,uke-flicker-rust.rs} "$work/camera/"
cp -- "$assets/flicker.rs" "$work/camera/"
(
    cd "$work/camera"
    printf '\n#[cfg(test)] mod flicker;\n' >>uke-flicker-rust.rs
    rustc --edition=2021 --test --cfg 'feature="kernel-ffi"' -D warnings \
        -W missing-docs -W unreachable-pub -C overflow-checks=yes \
        --target aarch64-unknown-linux-gnu --sysroot="$SENEMOS_ARM64_ROOT/usr" \
        -C target-feature=+crt-static -C linker=clang \
        -C link-arg=--target=aarch64-redhat-linux \
        -C link-arg=--sysroot="$SENEMOS_ARM64_ROOT" \
        -C link-arg=--gcc-install-dir="$SENEMOS_ARM64_ROOT/usr/lib/gcc/aarch64-redhat-linux/16" \
        -C link-arg=-L"$SENEMOS_ARM64_ROOT/usr/lib64" -C link-arg=-fuse-ld=lld \
        uke-flicker-rust.rs -o test
    readelf -h test |grep -Eq 'Machine: +AArch64$'
    if readelf -l test |grep -w INTERP;then exit 1;fi
    timeout 30 "$SENEMOS_QEMU" ./test --test-threads=1 |tee result
    grep -Eq '^test result: ok\. [1-9][0-9]* passed; 0 failed; 0 ignored;' result
)
sha256sum --quiet --strict -c "$assets/after.sha256"
(cd "$root";sha256sum --quiet --strict -c "$work/inputs")
printf 'Passed %d ARM64 C runs, the ARM64 Rust tests and the native host suite. No device tests.\n' \
    "$(wc -l <"$work/passed")"
