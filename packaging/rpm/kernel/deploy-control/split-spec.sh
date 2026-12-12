#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Apply only to the assembled, still unpublished cumulative recipe.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 2 && -s $1 && ! -e $2 && ! -L $2 ]] ||
    { echo "Usage: $0 CUMULATIVE_SPEC NEW_SPEC" >&2; exit 2; }
source=$(realpath -e "$1") output=$(realpath -m "$2")
here=$(dirname "$(realpath -e "$0")")
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
cp "$source" kernel.spec
git apply --no-index --whitespace=error-all "$here/split.patch"
family=senemos-uke-linux-kernel-mainline-unstable
args=(--target aarch64 --define 'dist .fc46')
packages() { rpmspec "${args[@]}" -q --qf "%{NAME} %{VERSION}-%{RELEASE} %{ARCH}\n" "$1"; }
packages "$source" >original
packages kernel.spec >split
cmp original split
read -r name evr arch <original
[[ $name == "$family" && $evr =~ ^7[.]3[.]8-[1-9][0-9]*[.]fc46$ && $arch == aarch64 ]]
rpmspec "${args[@]}" -P kernel.spec >expanded
awk -v requirement="Requires: $family-deploy-control = $evr" '
    /^%package / {pkg=$2}
    $0==requirement {seen[pkg]++}
    END {exit !(seen["core"]==1 && seen["devel"]==1 && length(seen)==2)}
' expanded
for phase in prep build install check; do
    awk -v phase="%$phase" '
        $0==phase {active=1; count++;next}
        /^%(prep|build|install|check|files)( |$)/ {active=0}
        active
        END {if(count!=1)exit 1}
    ' expanded | bash -n
done
install -m644 kernel.spec "$output"
