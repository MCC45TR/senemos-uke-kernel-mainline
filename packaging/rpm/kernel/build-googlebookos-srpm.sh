#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
umask 077

if [[ $# != 4 && ( $# != 5 || $5 != --with-ram-probe ) ]]; then
    printf 'Usage: %s SIGNED_FEDORA_SRPM SIGNED_FEDORA_CORE_RPM GBOS_BUILD_REVISION OUTPUT_DIR [--with-ram-probe]\n' "$0" >&2
    exit 64
fi
parent=$(realpath -e -- "$1")
core=$(realpath -e -- "$2")
revision=$3
output=$(realpath -m -- "$4")
[[ $revision =~ ^[1-9][0-9]*$ ]]
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../.." && pwd)
family=senemos-uke-linux-kernel-mainline-unstable
artifact=senemos-uke-linux-kernel-mainline-gbos-build
fingerprint=2204a661ea630a5303500085538797e72a3e4eca
key_url=https://download.copr.fedorainfracloud.org/results/mcc45tr/uke-linux-unstable/pubkey.gpg

work=$(mktemp -d "$output.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
mkdir "$work"/{SOURCES,SPECS,SRPMS,trust}
curl -qfsSL --proto '=https' --max-time 30 --max-filesize 16384 "$key_url" -o "$work/key.gpg"
actual=$(gpg --batch --with-colons --show-keys "$work/key.gpg" |
    awk -F: '$1=="fpr" && !seen++ {print tolower($10)}')
[[ $actual == "$fingerprint" ]]
rpmkeys --dbpath "$work/trust" --import "$work/key.gpg"
for rpm in "$parent" "$core"; do
    rpmkeys --dbpath "$work/trust" --checksig -v "$rpm" > "$work/signatures"
    [[ $(grep -Fc "key fingerprint: $fingerprint: OK" "$work/signatures") == 2 ]]
    ! grep -Eq 'NOKEY|BAD|NOT OK' "$work/signatures"
done

formats='%{NAME} %{VERSION} %{RELEASE} %{ARCH} %{SOURCEPACKAGE}\n'
read -r name linux package_release arch source_flag < <(rpm -qp --dbpath "$work/trust" --qf "$formats" "$parent")
[[ $name == "$family" && $linux =~ ^[0-9]+\.[0-9]+\.[0-9]+$ && $arch == aarch64 && $source_flag == 1 &&
    $package_release =~ ^[1-9][0-9]*\.fc[0-9]+$ ]]
[[ $(rpm -qp --dbpath "$work/trust" --qf "$formats" "$core") == "$family-core $linux $package_release aarch64 (none)" ]]
[[ $(rpm -qp --dbpath "$work/trust" --qf '%{SOURCERPM}' "$core") == "$family-$linux-$package_release.src.rpm" ]]
fedora_release=$linux-${package_release%%.*}-unstable
(cd "$work/SOURCES"; rpm2cpio "$parent" | cpio -id --quiet --no-absolute-filenames)
fedora_spec=$work/SOURCES/$family.spec
[[ -s $fedora_spec ]]
rpm2cpio "$core" | cpio -i --quiet --to-stdout "./usr/lib/modules/$fedora_release/config" > "$work/SOURCES/gbos-fedora.config"
grep -Fxq 'CONFIG_QCOM_UKE_ABL_DT=y' "$work/SOURCES/gbos-fedora.config"
grep -Fxq 'CONFIG_INITRAMFS_FORCE=y' "$work/SOURCES/gbos-fedora.config"

profile_commit=$(git -C "$root" rev-parse HEAD)
git -C "$root" archive "$profile_commit" Makefile \
    kernel/configs/profiles/googlebookos.config kernel/patches/boot/googlebookos \
    kernel/patches/compatibility/googlebookos \
    tools/build/{check-googlebookos-module,configure-googlebookos,prepare-googlebookos-source}.sh \
    packaging/rpm/kernel/export-googlebookos-kernel.sh \
    boot/image/{stage-googlebookos-ram-probe,stage-googlebookos-modules,googlebookos-ram-probe-init,googlebookos-ram-probe-adsp}.sh \
    | xz -T2 > "$work/SOURCES/gbos-profile.tar.xz"
(cd "$work/SOURCES"; sha256sum gbos-fedora.config gbos-profile.tar.xz) > "$work/SOURCES/gbos-inputs.sha256"
parent_hash=$(sha256sum "$parent" | cut -d ' ' -f1)
core_hash=$(sha256sum "$core" | cut -d ' ' -f1)
spec=$work/SPECS/$artifact.spec
ram_probe=0
[[ $# == 4 ]] || ram_probe=1
GBOS_RAM_PROBE=$ram_probe bash "$root/packaging/rpm/kernel/project-googlebookos-spec.sh" "$fedora_spec" \
    "$artifact" "$revision" "$fedora_release" "$parent_hash" "$core_hash" "$profile_commit" > "$spec"

rpmspec -P --target aarch64 "$spec" > "$work/expanded.spec"
sed -n '/^%prep$/,/^%files$/{ /^%\(prep\|build\|install\|files\)$/!p; }' "$work/expanded.spec" | bash -n
[[ $(rpmspec -q --target aarch64 --rpms --qf '%{NAME}\n' "$spec") == "$artifact" ]]
if grep -Eq '^(Requires|Provides):.*(installonlypkg|kernel-uname-r|uke-kernel-update)' "$work/expanded.spec"; then
    printf 'Unexpected Fedora kernel delivery metadata.\n' >&2
    exit 1
fi
rpmbuild -bs --define "_topdir $work" "$spec"
mkdir -p -- "$output"
install -m644 "$work"/SRPMS/*.src.rpm "$output/"
printf 'Prepared %s from the signed %s source and config.\n' "$artifact" "$fedora_release"
