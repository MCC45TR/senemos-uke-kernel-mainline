#!/usr/bin/bash
set -Eeuo pipefail
export LC_ALL=C
[[ $(uname -m) == aarch64 ]]
assets=$(realpath -e "${1:?validation inputs}")
config=$(realpath -e "${2:?kernel reference configuration}")
keyfile=$(realpath -e "${3:?project public key}")
report=$(realpath -m "${4:?validation report}")
mkdir parent
cd parent
top=$PWD
mkdir SOURCES SPECS trust
parent=senemos-uke-linux-kernel-mainline-7.3.5-48.fc46.src.rpm
base=https://download.copr.fedorainfracloud.org/results/mcc45tr/uke-linux-unstable/fedora-rawhide-aarch64/11373931-senemos-uke-linux-kernel-mainline
fingerprint=2204a661ea630a5303500085538797e72a3e4eca
curl -qfsSL --proto '=https' --retry 2 --max-time 220 --max-filesize 180000000 "$base/$parent" -o "$parent"
printf '%s  %s\n' 5ee64ba5644e37a066299acf7336f03ae898d43f385230a0bfa37457d57df051 "$parent" |
    sha256sum -c --strict
[[ $(gpg --batch --with-colons --show-keys "$keyfile" | awk -F: '$1=="fpr"{print tolower($10);exit}') == "$fingerprint" ]]
rpmkeys --dbpath "$PWD/trust" --import "$keyfile"
rpmkeys --dbpath "$PWD/trust" --checksig -v "$parent" > parent-signatures.txt
[[ $(grep -Fc "key fingerprint: $fingerprint: OK" parent-signatures.txt) == 2 ]]
! grep -Eq 'NOKEY|BAD|NOT OK' parent-signatures.txt
rpm2cpio "$parent" | (cd SOURCES; cpio -id --quiet --no-absolute-filenames)
spec=senemos-uke-linux-kernel-mainline.spec
mv "SOURCES/$spec" "SPECS/$spec"
[[ $(grep -c '^bash boot-recipe/src/boot/build-payload.sh "\$PWD"' "SPECS/$spec") == 1 ]]
[[ $(grep -Fc '%global _uke_out %{_topdir}/native-kernel-out' "SPECS/$spec") == 1 ]]
# The sealed parent Kconfig digest includes the normal worker's initramfs path.
sed -e 's|^%global _uke_out .*|%global _uke_out /builddir/build/native-kernel-out|' \
    -e '/^bash boot-recipe\/src\/boot\/build-payload.sh "\$PWD"/,$d' \
    "SPECS/$spec" > SPECS/replay.spec
printf '\nbash "$O82_AMBIENT_ASSETS/check-prepared.sh"\n' >> SPECS/replay.spec
export O82_AMBIENT_ASSETS="$assets" O82_AMBIENT_CONFIG="$config"
export O82_AMBIENT_REPORT="$report" O82_AMBIENT_PARENT="$top"
rpmbuild -bc --nodeps --target aarch64 --define "_topdir $top" SPECS/replay.spec
test -s "$report"
