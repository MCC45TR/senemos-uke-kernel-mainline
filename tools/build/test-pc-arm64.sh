#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Exercise ownership, interruption recovery and replacement using a tiny fixture.
set -Eeuo pipefail
here=$(dirname "$(realpath -e "$0")")
if [[ $# == 2 ]]; then
    fixture=$(realpath -e "$2")
    (cd "$fixture"; sha256sum --strict --quiet -c SHA256SUMS)
fi
scratch=$(mktemp -d "${1:-$PWD}/pc-arm64-test.XXXXXXXX")
trap 'rm -rf -- "$scratch"' EXIT
cd "$scratch"
mkdir -p bin linux/scripts linux/arch/arm64/boot/dts/qcom
echo fixture >linux/scripts/Makefile.build
echo fixture >linux/arch/arm64/boot/dts/qcom/sm7675-xiaomi-uke.dts
echo true >linux/scripts/config
printf 'CONFIG_%s=y\n' ARM64 ARCH_QCOM MODULES MODULE_SIG_FORCE MODULE_SIG_ALL RUST >seed
ln -s linux linux-7.4.0-uke
ln -s seed local-seed.config
unset SENEMOS_SOURCE SENEMOS_CONFIG
export IMAGE_CALLS="$scratch/image-calls"
launch() { "$here/pc-senemos.sh" "$scratch" "$@"; }
cat >bin/make <<'MAKE'
#!/usr/bin/bash
set -eu
[[ ${KRUSTFLAGS:-} == -Dwarnings && ${HOSTRUSTFLAGS:-} == -Dwarnings ]]
for arg; do
    case "$arg" in
        O=*) out=${arg#O=} ;;
        INSTALL_MOD_PATH=*) dest=${arg#INSTALL_MOD_PATH=} ;;
        kernelversion) echo 7.4.0 ;;
        kernelrelease) echo 7.4.0-uke-local ;;
        Image)
            [[ ${FAIL:-} != 1 ]] || exit 9
            printf '%s\n' "$*" >>"$IMAGE_CALLS"
            mkdir -p "$out"/{arch/arm64/boot/dts/qcom,certs}
            touch "$out"/{vmlinux,System.map,Module.symvers,certs/signing_key.x509}
            touch "$out/arch/arm64/boot/dts/qcom/sm7675-xiaomi-uke.dtb"
            if [[ -n ${RPM_FIXTURE:-} ]]; then
                cp "$RPM_FIXTURE"/{Image,sm7675-xiaomi-uke.dtb} "$out/arch/arm64/boot/"
                mv "$out/arch/arm64/boot/sm7675-xiaomi-uke.dtb" "$out/arch/arm64/boot/dts/qcom/"
                cp "$RPM_FIXTURE"/{System.map,Module.symvers} "$out/"
                cp "$RPM_FIXTURE/signing_key.x509" "$out/certs/"
                exit
            fi
            echo "$BUILD" >"$out/arch/arm64/boot/Image" ;;
    esac
done
if [[ -n ${dest:-} ]]; then
    dir=$dest/lib/modules/7.4.0-uke-local/kernel
    mkdir -p "$dir"
    if [[ -n ${RPM_FIXTURE:-} ]]; then
        tar --zstd -xf "$RPM_FIXTURE/modules.tar.zst" -C "$dest"
        exit
    fi
    touch "$dir/test.ko"
fi
MAKE
printf '%s\n' '#!/usr/bin/bash' 'echo "Machine: AArch64"' >bin/llvm-readelf
chmod +x bin/*
export PATH="$PWD/bin:$PATH" BUILD=first JOBS=1
export KRUSTFLAGS=-Awarnings HOSTRUSTFLAGS=-Awarnings
state=$PWD/.senemos-arm64
run() { "$here/pc-arm64.sh" linux seed "$PWD" --image-only; }
reject() {
    if run >refusal 2>&1; then echo 'Unexpected success' >&2; exit 1; fi
    grep -Fq "$1" refusal
}
mkdir -m700 outside
echo preserve >outside/sentinel
ln -s outside "$state"
reject 'Refusing unowned'
unlink "$state"
mkdir -m700 "$state"
reject 'Refusing unowned'
echo senemos-private-arm64-v1 >"$state/.owner"
ln -s "$PWD/outside" "$state/work"
reject 'Refusing unexpected work'
unlink "$state/work"
mkdir -m700 "$state/work"
echo untouched >"$state/work/file"
reject 'Refusing unexpected work'
grep -Fxq untouched "$state/work/file"
cp "$state/.owner" "$state/work/"
exec 7<"$state"
flock -n 7
reject 'A build is active'
flock -u 7
counter=$state/last-rpm-7.4.0
# A prior Linux base must never seed the new revision counter.
mkdir -p -m700 "$state/latest/rpms"
chmod 700 "$state/latest"
cp "$state/.owner" "$state/latest/"
cp "$state/.owner" "$state/latest/rpms/"
echo 127 >"$state/latest/rpms/REVISION"
echo 7.3.8-uke-local >"$state/latest/kernel.release"
"$here/pc-arm64.sh" - - "$PWD" --status | grep -Fx "Next: 7.4.0-1"
echo 7.4.0-uke-local >"$state/latest/kernel.release"
"$here/pc-arm64.sh" - - "$PWD" --status | grep -Fx "Next: 7.4.0-128"
rm -r -- "$state/latest/rpms"

echo 44 >"$counter"
run
echo stale >"$state/latest/old"
if FAIL=1 run; then exit 1; fi
[[ ! -e $state/work && -e $state/latest/old ]]
grep -Fxq first "$state/latest/Image"
BUILD=second run
[[ ! -e $state/work && ! -e $state/latest/old ]]
grep -Fxq second "$state/latest/Image"
grep -Fxq preserve outside/sentinel
(cd "$state/latest"; sha256sum --strict --quiet -c SHA256SUMS)
echo 'Local build storage tests passed'
[[ $(<"$counter") == 44 ]]
# No production settings, VM or source RPM are available in this workspace.
: >image-calls
if JOBS=33 launch >refusal 2>&1; then exit 1; fi
grep -Fq 'JOBS must be 1 to 32' refusal
if launch --development --production >refusal 2>&1; then exit 1; fi
grep -Fq 'Usage:' refusal
[[ ! -s image-calls ]]
# Never pair a new tree with the old workspace seed by accident.
mkdir pc-development
ln -s ../linux pc-development/linux-7.4.0-uke
if JOBS=33 launch >refusal 2>&1; then exit 1; fi
grep -Fq 'pc-development/local-seed.config' refusal
ln -s ../seed pc-development/local-seed.config
unlink local-seed.config
unlink linux-7.4.0-uke
if JOBS=33 launch --development >refusal 2>&1; then exit 1; fi
grep -Fq 'JOBS must be 1 to 32' refusal
if [[ -n ${fixture:-} ]]; then
    # Reach real RPM publication through the no-argument entry point.
    cp "$fixture/config" seed
    available=$(nproc)
    jobs=$((available < 32 ? available : 32))
    JOBS= RPM_FIXTURE=$fixture launch | tee build.log
    [[ $(wc -l <image-calls) == 1 ]]
    grep -Fq -- "-j$jobs Image modules qcom/sm7675-xiaomi-uke.dtb" image-calls
    grep -Fxq "Packaging development RPMs with $jobs jobs" build.log
    for stage in prepare kernel_compile module_install_compress rpm_package; do
        grep -Eq "^UKE_BUILD_STAGE $stage elapsed_s=[0-9]+" build.log
    done
    [[ ! -e $state/production && ! -e $state/production-keys ]]
    rpms=$state/latest/rpms
    [[ $(<"$counter") == 45 && $(<"$rpms/REVISION") == 45 ]]
    [[ $(find "$rpms" -name '*-7.4.0-45.*aarch64.rpm' | wc -l) == 2 ]]
    "$here/pc-arm64.sh" - - "$PWD" --status | grep -Fx 'Next: 7.4.0-46'
    (cd "$rpms"; sha256sum --strict --quiet -c SHA256SUMS)
    cp "$rpms/local-rpm-key.asc" original.asc
    cp "$rpms/SHA256SUMS" first
    echo corrupt >>"$state/latest/Image"
    if launch --rpm-only >refusal 2>&1; then exit 1; fi
    cmp first "$rpms/SHA256SUMS"
    [[ $(<"$counter") == 45 ]]
    [[ ! -e $state/work ]]
    cp "$fixture/Image" "$state/latest/Image"
    # Simulate interruption immediately after publishing the previous pair.
    echo 44 >"$counter"
    launch --rpm-only
    [[ $(wc -l <image-calls) == 1 ]]
    [[ $(<"$counter") == 46 && $(<"$rpms/REVISION") == 46 ]]
    [[ $(find "$rpms" -name '*-7.4.0-46.*aarch64.rpm' | wc -l) == 2 ]]
    cmp original.asc "$rpms/local-rpm-key.asc"
    [[ $(find "$rpms" -name '*.rpm' | wc -l) == 2 && ! -e $state/work ]]
    (cd "$rpms"; sha256sum --strict --quiet -c SHA256SUMS)
    echo malformed >"$counter"
    if launch --rpm-only >refusal 2>&1; then exit 1; fi
    grep -Fq 'Invalid revision' refusal
    [[ $(<"$rpms/REVISION") == 46 ]]
    GNUPGHOME=$state/rpm-keys gpgconf --kill gpg-agent
    echo 'Local RPM publication and replacement tests passed'
fi
