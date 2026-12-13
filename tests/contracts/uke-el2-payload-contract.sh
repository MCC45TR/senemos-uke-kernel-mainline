#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail

if [[ $# != 1 || ! -f $1/arch/arm64/kernel/head.S ]]; then
    echo 'Usage: uke-el2-payload-contract.sh LINUX_7_3_6_SOURCE' >&2
    exit 64
fi
upstream=$(realpath -e "$1")
here=$(cd -- "$(dirname -- "$0")" && pwd -P)
runner="$here/../../tools/build/with-uke-el2-observation.sh"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
tree="$tmp/tree"
mkdir -p "$tree/boot-recipe/src/boot" "$tree/scripts" "$tmp/bin" "$tmp/base"
files=(arch/arm64/Kconfig arch/arm64/include/asm/smp.h arch/arm64/kernel/head.S arch/arm64/kernel/smp.c)
for file in "${files[@]}"; do install -Dm0644 "$upstream/$file" "$tree/$file"; done

cat > "$tree/boot-recipe/src/boot/build-payload.sh" <<'PRODUCER'
set -euo pipefail
kernel=$1 out=$2 localversion=-${4#*-} jobs=$5
test "$SENEMOS_PUBLICATION_ABI" = "$4"
make -C "$kernel" O="$out" LOCALVERSION="$localversion" -j"$jobs" Image
test -s "$out/uke-el2-link.sha256"
PRODUCER
printf 'printf "CONFIG_%%s=y\\n" "$4" >> "$2"\n' > "$tree/scripts/config"

cat > "$tmp/bin/make" <<'MAKE'
#!/usr/bin/env bash
set -euo pipefail
test "$2" = 'LOCALVERSION=-3101-kvm'
if [[ ${EXPECT_RELEASE_ARGUMENT:-0} == 1 ]]; then
    test "$3" = 'KERNELRELEASE=7.3.6-3101-kvm'
fi
case " $* " in
    *' olddefconfig ') exit 0 ;;
    *' Image modules ') ;;
    *) exit 64 ;;
esac
out=${1#O=}
if [[ ${MUTATE_MODULE:-0} == 1 ]]; then printf 'different module\n' > "$out/control.ko"; fi
printf '%s\n' "$UKE_EL2_EXPECTED_MARKER" > "$out/arch/arm64/boot/Image"
MAKE
chmod 0755 "$tmp/bin/make"

seed() {
    mkdir -p "$1/arch/arm64/boot" "$1/certs"
    printf 'CONFIG_KVM=y\n' > "$1/.config"
    printf 'symbol inventory\n' > "$1/Module.symvers"
    printf 'control.o\n' > "$1/modules.order"
    printf 'control module\n' > "$1/control.ko"
    printf 'fixture key\n' > "$1/certs/signing_key.pem"
    printf 'fixture certificate\n' > "$1/certs/signing_key.x509"
}

seed "$tmp/success"
SENEMOS_PUBLICATION_ABI=7.3.6-31-unstable PATH="$tmp/bin:$PATH" bash "$runner" no-call \
    "$tree" "$tmp/success" "$tmp/base" 7.3.6-3101-kvm 2
grep -Fxq 'CONFIG_ARM64_UKE_EL_ENTRY_TRACE=y' "$tmp/success/.config"
(cd "$tmp/success" && sha256sum --quiet -c uke-el2-link.sha256)

producer="$tree/boot-recipe/src/boot/build-payload.sh"
sed -i '/^make -C /i release_args=(LOCALVERSION="$localversion" KERNELRELEASE="$4")' "$producer"
sed -i 's|^make -C "\$kernel" O="\$out" LOCALVERSION="\$localversion" -j"\$jobs" Image$|make -C "$kernel" O="$out" "${release_args[@]}" -j"$jobs" Image|' "$producer"
seed "$tmp/array-release"
EXPECT_RELEASE_ARGUMENT=1 PATH="$tmp/bin:$PATH" bash "$runner" no-call "$tree" \
    "$tmp/array-release" "$tmp/base" 7.3.6-3101-kvm 2
(cd "$tmp/array-release" && sha256sum --quiet -c uke-el2-link.sha256)

seed "$tmp/failure"
if MUTATE_MODULE=1 PATH="$tmp/bin:$PATH" bash "$runner" no-call "$tree" "$tmp/failure" \
    "$tmp/base" 7.3.6-3101-kvm 2 > "$tmp/failure.log" 2>&1; then
    echo 'Changed module input was admitted' >&2
    exit 1
fi
test ! -e "$tmp/failure/uke-el2-link.sha256"
test "$(<"$tmp/failure/.config")" = 'CONFIG_KVM=y'
grep -Fq 'modules.before' "$tmp/failure.log"
for file in "${files[@]}"; do cmp -- "$upstream/$file" "$tree/$file"; done
sed -i '/^make -C /s/$/ modules/' "$producer"
if PATH="$tmp/bin:$PATH" bash "$runner" no-call "$tree" "$tmp/failure" \
    "$tmp/base" 7.3.6-3101-kvm 2 > "$tmp/unsupported.log" 2>&1; then
    echo 'A producer without the final Image link was accepted' >&2
    exit 1
fi
grep -Fxq 'Expected one final boot Image link, found 0' "$tmp/unsupported.log"
if PATH="$tmp/bin:$PATH" bash "$runner" no-call "$tree" "$tmp/failure" "$tmp/base" \
    7.3.6-31-unstable 2 >/dev/null 2>&1; then
    echo 'Production ABI was admitted' >&2
    exit 1
fi
printf 'Uke diagnostic payload link fixtures passed\n'
