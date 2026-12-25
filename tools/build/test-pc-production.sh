#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# PC-only. Use an isolated state directory and a real, locally pinned source.
set -Eeuo pipefail
umask 077
[[ $# == 2 && $EUID != 0 && $(uname -m) == x86_64 ]]
here=$(dirname "$(realpath -e "$0")")
settings=$(realpath -e "$1")
scratch=$(mktemp -d "$2/test-full.XXXXXXXX")
trap 'rm -rf --one-file-system -- "$scratch"' EXIT
cd "$scratch"
install -m600 "$settings" pc-production.env
# shellcheck disable=SC1091
source ./pc-production.env
bash "$here/test-pc-package-inputs.sh"
state=$scratch/.senemos-arm64
mkdir -m700 "$state" "$state/production"
echo senemos-private-arm64-v1 >"$state/.owner"
echo senemos-production-v1 >"$state/production/.owner"
echo "old" >"$state/production/check"
echo 41 >"$state/last-rpm-7.3.8"
run() { bash "$here/pc-senemos.sh" "$scratch" "$@"; }
refuse() {
    if run "$@" >refused 2>&1; then echo "Unexpected success $*" >&2;exit 1;fi
    [[ $(<"$state/production/check") == old && $(<"$state/last-rpm-7.3.8") == 41 ]]
    [[ -z $(find "$state" -maxdepth 1 -name 'full.*' -print -quit) ]]
}
(
    export XDG_CACHE_HOME="$scratch/cache"
    mkdir -p "$XDG_CACHE_HOME/uke-build"
    echo retain >"$XDG_CACHE_HOME/uke-build/input"
    if bash "$here/pc-cache.sh" before 8388608 2>failure;then exit 1;fi
    grep -Fq "Insufficient cache budget" failure
    [[ $(<"$XDG_CACHE_HOME/uke-build/input") == retain ]]
    bash "$here/pc-cache.sh" before 1024
    bash "$here/pc-cache.sh" after
)
run --help >usage
grep -q -- --check-production usage
grep -q -- --prepare-source usage
grep -q -- --test-candidate usage
digest=$(printf '%064d' 0)
batch=(--test-candidate "$scratch" "$settings" "$SRPM" "$SRPM_SHA256")
refuse "${batch[@]}"
grep -Fq 'Usage:' refused
refuse "${batch[@]}" bad
grep -Fq 'Usage:' refused
refuse "${batch[@]}" "$digest"
grep -Fq 'No complete local production result' refused
mkdir "$state/production-keys"
echo fixture >"$state/production-keys/fingerprint"
echo 7.3.8-36-unstable >"$state/production/kernel.release"
echo fixture >"$state/production/SHA256SUMS"
refuse "${batch[@]}" "$digest"
grep -Fq 'Core digest mismatch' refused
echo "$digest  rpms/senemos-uke-linux-kernel-mainline-unstable-core-7.3.8-36.fc46.aarch64.rpm" >"$state/production/SHA256SUMS"
refuse "${batch[@]}" "$digest"
grep -Fq 'Source receipt mismatch' refused
rm "$state"/production/{kernel.release,SHA256SUMS} "$state/production-keys/fingerprint"
rmdir "$state/production-keys"
refuse --other
echo "export SENEMOS_VM_DIGEST=broken" >>pc-production.env
refuse --check-production
grep -Fq "VM fixture digest mismatch" refused
install -m600 "$settings" pc-production.env
refuse --production fixture
# Exercise the filesystem gate without consuming space or starting a build.
mkdir simulated
cat >simulated/df <<'SH'
#!/usr/bin/bash
if [[ $1 == -Pk ]];then
    echo "Filesystem 1024-blocks Used Available Capacity Mounted"
    echo "test 99999999 0 $((SPACE_GIB * 1024 * 1024)) 0% /"
else
    exec /usr/bin/df "$@"
fi
SH
chmod 755 simulated/df
(
    export PATH="$scratch/simulated:$PATH" SPACE_GIB=43
    invalid=$(printf %064d 0)
    refuse --production "$SRPM" "$invalid"
    grep -Fq 'Need 44 GiB free including reserve' refused
    export SPACE_GIB=30
    refuse --prepare-source "$SRPM" "$invalid"
    grep -Fq "Need 31 GiB free including reserve" refused
    export SPACE_GIB=44
    refuse --production "$SRPM" "$invalid"
    grep -Fq 'Source digest mismatch' refused
)
refuse --production "$SRPM" bad
refuse --check-production "$SRPM" "$(printf %064d 0)"
grep -Fq 'Source digest mismatch' refused
refuse --verify-production
grep -Fq "No complete local production result" refused
SENEMOS_SOURCE=/ refuse --production
grep -Fq 'prepared-tree overrides' refused
exec 8<"$state"
flock -n 8
refuse "${batch[@]}" "$digest"
grep -Fq 'Build in progress' refused
refuse --prepare-source
grep -Fq "Build in progress" refused
refuse --production
grep -Fq 'Build in progress' refused
mkdir -m700 "$state/full.abcdefgh"
record=$state/full.abcdefgh/.operation
printf '%s %s\n' --test-candidate "$digest" >"$record"
run --status >status
grep -Fxq 'Build or verification active' status
if grep -q '^Active source' status;then exit 1;fi
exec 7<"$record"
flock -n 7
run --status >status
grep -Fxq 'Active operation: --test-candidate' status
grep -Fxq "Active source SHA-256 (requested): $digest" status
grep -Fxq "Default source SHA-256: $SRPM_SHA256" status
printf "%s %s\n" --prepare-source "$digest" >"$record"
run --status >status
grep -Fxq "Active operation: --prepare-source" status
SENEMOS_PREP_CACHE=0 run --status >status
grep -Fxq "Production prep cache: disabled" status
printf '%s %s\n' --production invalid >"$record"
run --status >status
if grep -q '^Active source' status;then exit 1;fi
exec 7<&-
rm "$record"
rmdir "$state/full.abcdefgh"
exec 8<&-
run --check-production
[[ $(<"$state/production/check") == old && $(<"$state/last-rpm-7.3.8") == 41 ]]
[[ -z $(find "$state" -maxdepth 1 -name 'full.*' -print -quit) ]]
rustc --edition 2024 -Dwarnings --test "$here/pc-payload-audit.rs" -o audit
./audit
echo 'PASS full input pin, toolchain, offline isolation, lock and previous output retention'
