#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Check that a partial launcher copy fails before it starts a build.
set -Eeuo pipefail
umask 077
src=$(dirname "$(realpath -e "$0")")
tree=$(mktemp -d)
trap 'rm -rf -- "$tree"' EXIT
pkg=packaging/rpm/kernel
mkdir -p "$tree"/{tools/build,"$pkg/deploy-control"}
cp "$src/pc-production.sh" "$tree/tools/build/"
cd "$tree"
mkdir .senemos-arm64
echo senemos-private-arm64-v1 >.senemos-arm64/.owner
touch input.src.rpm
# Stop at the first filesystem query. No free-space assumptions or real build.
printf '#!/usr/bin/bash\necho hit >"%s/space-check"\nexit 1\n' "$tree" >df
chmod +x df
export PATH="$tree:$PATH"
run() {
    local expected=$1 mode=${2:---production} rc=0
    : >space-check
    bash tools/build/pc-production.sh "$tree" "$tree/input.src.rpm" \
        "$(printf '%064d' 0)" "$mode" >result 2>&1 || rc=$?
    if [[ $expected == ok ]]; then
        [[ $rc == 1 && -s space-check ]]
    else
        [[ $rc == 1 && ! -s space-check ]] && grep -Fq "Missing package input: $expected" result || {
            cat result >&2
            echo "Expected rejection of $expected, got exit $rc" >&2
            exit 1
        }
    fi
    [[ ! -e .senemos-arm64/production ]]
}
files=( "$pkg"/deploy-control/{check-tree.sh,check-boot.sh,verify-installed}
        tools/build/inspect-embedded-initramfs.sh "$pkg/pc-deploy-control.spec" )
for file in "${files[@]}"; do cp "$src/../../$file" "$file";done
run ok
run ok --verify-production
for file in "${files[@]}";do
    mv "$file" "$file.saved"
    run "$file"
    if [[ $file == *.spec ]];then
        run ok --verify-production
    else
        run "$file" --verify-production
    fi
    : >"$file"
    run "$file"
    mv "$file.saved" "$file"
done
run ok
echo 'PASS incomplete deployment inputs rejected before building'
