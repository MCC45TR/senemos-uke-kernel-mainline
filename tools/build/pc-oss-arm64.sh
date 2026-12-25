#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Replay a trusted runtime layer without changing the supplied tree.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ ( $# == 2 || $# == 3 || ( $# == 4 && $4 == --extended ) ) &&
   $EUID != 0 && $(uname -m) == x86_64 ]]
root=$(realpath -e -- "$1")
assets=$(realpath -e -- "$2")
here=$(dirname "$(realpath -e -- "$0")")
[[ -d $root ]]
if (( $# >= 3 ));then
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
verify_layer() (
    cd "$1"
    sha256sum --quiet --strict -c SHA256SUMS
    { echo SHA256SUMS; cut -c67- SHA256SUMS; } |sort >"$work/expected"
    find . -mindepth 1 -type f -printf '%P\n' |sort |cmp - "$work/expected"
    [[ -z $(find . -mindepth 1 ! -type f -print -quit) ]]
)
extract_layer() {
    local name=$1 dir=$2 extra=${3:-} archive expected
    expected=$(awk -F '\t' -v f="$name.tar.xz" '$1==f && $3~/^-/ {print $2}' "$work/digests")
    [[ $expected =~ ^[a-f0-9]{64}$ ]]
    # Only extract named flat directories. Source653 also carries controllers.
    archive=$work/archives/$name.tar.xz
    [[ -f $archive && ! -L $archive ]]
    [[ $(sha256sum <"$archive" |cut -d' ' -f1) == "$expected" ]]
    tar -tJvf "$archive" --numeric-owner |awk -v dir="$dir" -v extra="$extra" '
        BEGIN { want[dir]=1; if(extra!="") want[extra]=1 }
        NF!=6 || split($6,p,"/")!=2 || !(p[1] in want) {exit 1}
        /^d/ && p[2]=="" {dirs[p[1]]++; next}
        !/^-/ {exit 1}
        p[2]!~/^[a-zA-Z0-9_-][a-zA-Z0-9_.-]*$/ {exit 1}
        seen[$6]++ {exit 1}
        END {for (d in want) if(dirs[d]!=1) exit 1}'
    tar -xJf "$archive" --no-same-owner --no-same-permissions -C "$work"
    verify_layer "$work/$dir"
    if [[ -n $extra ]];then verify_layer "$work/$extra";fi
    printf 'Verified %s archive %s\n' "$name" "$expected"
}
layers=()
if (( $# >= 3 ));then
    srpm=$assets
    [[ $(sha256sum <"$srpm" |cut -d' ' -f1) == "$3" ]] || {
        echo 'Source RPM digest mismatch' >&2
        exit 1
    }
    case $(rpm -qp --qf '%{NAME} %{ARCH} %{SOURCEPACKAGE} %{FILEDIGESTALGO}' "$srpm") in
        senemos-uke-linux-kernel-mainline-unstable" aarch64 1 8"|senemos-uke-linux-kernel-mainline-dev" aarch64 1 8") ;;
        *) exit 1 ;;
    esac
    rpm -qp --qf '[%{FILENAMES}\t%{FILEDIGESTS}\t%{FILEMODES:perms}\n]' "$srpm" >"$work/digests"
    printf 'Verified source RPM %s\n' "$3"
    archives=(uke-oss-runtime-738.tar.xz)
    if (( $# == 4 ));then
        archives+=(uke-{wlan-pno,fastrpc-controllers,compressed-geometry}-738.tar.xz)
    fi
    # Read the payload once, selecting exact names in a private directory.
    mkdir "$work/archives"
    (
        cd "$work/archives"
        rpm2cpio "$srpm" |cpio --quiet --no-absolute-filenames --no-preserve-owner \
            -i "${archives[@]}" "${archives[@]/#/.\/}"
    )
    if (( $# == 4 ));then
        layers=("$work/uke-wlan-pno-738" "$work/uke-fastrpc-ready-738" "$work/uke-compressed-geometry-738")
        extract_layer uke-wlan-pno-738 uke-wlan-pno-738
        extract_layer uke-fastrpc-controllers-738 uke-fastrpc-ready-738 oss-738
        extract_layer uke-compressed-geometry-738 uke-compressed-geometry-738
    fi
    extract_layer uke-oss-runtime-738 uke-oss-runtime-738
    assets=$work/uke-oss-runtime-738
else
    verify_layer "$assets"
fi
# Read only files that contribute to this fixture, including the unmodified
# DRM helper and EVA reply layouts used by the function extractors.
cat "$assets"/{before,fixture}.sha256 >"$work/inputs"
cat >>"$work/inputs" <<'INPUTS'
ed20408517091c3814b6d503c2d96ab16c19a1c5adc855d0e7810d46d0927615  drivers/media/platform/qcom/uke-eva-vpu5.h
0bf7aabed0c60e30bd965f3aa74b782f1571a57049a42d80a1a5d62d68322757  drivers/gpu/drm/display/drm_dp_helper.c
7f7958ee96e2dcd2329ef53422b1801eb2ba0a2f47febdc42cfb808a45754c5f  include/drm/display/drm_dp.h
fa49d29e5510ccf4516724dd9d34666c23873467ee0d7e0c02bca870eeb0c132  include/drm/display/drm_dp_helper.h
INPUTS
if (( ${#layers[@]} ));then
    for layer in "${layers[@]}";do cat "$layer/before.sha256" >>"$work/inputs";done
    cat >>"$work/inputs" <<'AUDIO'
0e25af6177ec8f1025fd5ad4795deaf27cdb4cfc4ea9cebd8d637d20daecd593  sound/soc/qcom/qdsp6/audioreach.h
27faf76245b0043c68cbf002d6361d2df1819e9c4247be2f3ed74467b55f0ffd  include/uapi/sound/compress_params.h
AUDIO
fi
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
for layer in "${layers[@]}" "$assets";do
    git apply --whitespace=error-all "$layer"/[0-9]*.patch
    sha256sum --quiet --strict -c "$layer/after.sha256"
done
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
if (( ${#layers[@]} ));then
    CC="$work/cc" bash "${layers[0]}/test-pno.sh" "$work/tree"
    CC="$work/cc" bash "${layers[1]}/test-ready.sh" "$work/tree"
    CC="$work/cc" bash "${layers[2]}/test-wire.sh" "$work/tree"
    printf '%s\n' check twt >"$work/runs"
    if grep -q '  drivers/net/wireless/ath/ath11k/ahb[.]c$' "${layers[0]}/before.sha256";then
        echo wow-pm >>"$work/runs"
    fi
    printf '%s\n' probe capability >>"$work/runs"
    if [[ -f ${layers[1]}/0002-fastrpc-page-rollback.patch ]];then
        echo pages >>"$work/runs"
    fi
    echo check >>"$work/runs"
else
    : >"$work/runs"
fi
CC="$work/cc" bash "$assets/check.sh" "$work/tree"
ufs=()
if [[ -f $assets/ufs-lu.c ]];then
    ufs=(ufs-lu)
    if grep -q "  drivers/soc/qcom/ice[.]c$" "$assets/before.sha256";then
        ufs+=(ice-pm)
    fi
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
extra=(eva usb usb-link drain)
protection=()
if [[ -f $assets/protection.c ]];then
    protection=(protection)
fi
# The initial fixture set predates EVA events, role switching,
# link power and AudioReach drain. Only its exact manifest has 13 tests.
if [[ $(sha256sum <"$assets/SHA256SUMS" |cut -d' ' -f1) == 24dde73542fd4945e7a8265fbeaf11273109c18a7cb00fdf0fe70df6fb60da8e ]];then
    extra=()
fi
printf '%s\n' "${ufs[@]}" dp dp-jack dp-status "${scanout[@]}" gem "${prime[@]}" "${extra[@]}" \
    "${iris[@]}" check adc touch stats charge "${protection[@]}" pen game test test >>"$work/runs"
cmp "$work/runs" "$work/passed"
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
for layer in "${layers[@]}" "$assets";do
    sha256sum --quiet --strict -c "$layer/after.sha256"
done
(cd "$root";sha256sum --quiet --strict -c "$work/inputs")
printf 'Passed %d ARM64 C runs, the ARM64 Rust tests and the native host suite. No device tests.\n' \
    "$(wc -l <"$work/passed")"
