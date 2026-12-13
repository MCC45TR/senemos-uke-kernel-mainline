#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
export LC_ALL=C
umask 077

if [[ $# != 4 || ! $3 =~ ^[1-9][0-9]*$ ]]; then
    echo 'Usage: build-uke-el2-observation-srpm.sh SIGNED_31_SRPM PROFILE REVISION OUTPUT_DIRECTORY' >&2
    exit 64
fi
parent=$(realpath -e -- "$1")
profile=$2
revision=$3
output=$(realpath -m -- "$4")
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../.." && pwd -P)
case $profile in
    no-call) abi=7.3.6-3101-kvm ;;
    query-only) abi=7.3.6-3102-kvm ;;
    no-call-diskless) abi=7.3.6-3103-kvm ;;
    query-only-diskless) abi=7.3.6-3104-kvm ;;
    *) exit 64 ;;
esac
artifact="senemos-uke-el2-$profile-build"
printf '%s  %s\n' e1e38b9cd5e5fff6316e2fa16d2af188beb6977cb7f76fa3aacc2fad52ca59a5 \
    "$parent" | sha256sum --strict -c -

work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
mkdir "$work"/{SOURCES,SPECS,SRPMS}
rpm2cpio "$parent" | (cd "$work/SOURCES" && cpio --quiet -id --no-absolute-filenames)
parent_spec="$work/SOURCES/senemos-uke-linux-kernel-mainline-unstable.spec"
test -s "$parent_spec"
source_commit=$(git -C "$root" rev-parse HEAD)
observation_sources=(
    kernel/patches/boot/uke-el2-observation \
    tools/build/{with-uke-el2-observation,uke-el2-observation-link}.sh \
    packaging/rpm/kernel/export-uke-el2-observation.sh
)
if [[ $profile == *-diskless ]]; then
    observation_sources+=(tools/build/make-uke-el2-entry-initramfs.sh boot/initramfs/uke-el2-entry-init.cpp)
fi
git -C "$root" archive "$source_commit" "${observation_sources[@]}" |
    xz -T2 > "$work/SOURCES/uke-el2-observation.tar.xz"
(cd "$work/SOURCES" && sha256sum uke-el2-observation.tar.xz) > "$work/SOURCES/uke-el2-observation-inputs.sha256"

spec="$work/SPECS/$artifact.spec"
bash "$root/packaging/rpm/kernel/project-uke-el2-observation-spec.sh" \
    "$parent_spec" "$artifact" "$profile" "$abi" "$revision" "$source_commit" > "$spec"
rpmspec --target aarch64 -P "$spec" > "$work/expanded.spec"
sed -n '/^%prep$/,/^%files$/{ /^%\(prep\|build\|install\|files\)$/!p; }' "$work/expanded.spec" | bash -n
test "$(rpmspec --target aarch64 -q --rpms --qf '%{NAME}\n' "$spec")" = "$artifact"
if grep -Eq '^(Requires|Provides):.*(installonlypkg|kernel-uname-r|uke-kernel-update)|^%(pre|post|preun|postun|pretrans|posttrans|trigger[a-z]*|filetrigger[a-z]*|transfiletrigger[a-z]*)([[:blank:]]|$)' "$work/expanded.spec"; then
    echo 'Runtime activation metadata is present in the diagnostic artifact' >&2
    exit 65
fi
rpmbuild -bs --target aarch64 --define "_topdir $work" "$spec"
mkdir -p -- "$output"
install -m0644 "$work"/SRPMS/*.src.rpm "$output/"
