#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Check the staged source and the independent production worker before compilation.
set -euo pipefail
export LC_ALL=C
[[ $# == 3 ]] || { echo "Usage: $0 SPEC UKE_740 DEPLOY_CONTROL" >&2; exit 2; }
spec=$1
tree=$2
ctl=$3
[[ $(grep -c '^Version:' "$spec") == 1 ]]
grep -Fxq 'Version: 7.4.0' "$spec"
grep -Fxq '%global krel %{version}-%{normal_rpm_release}-unstable' "$spec"
rev=$(awk '$1=="%global" && $2=="normal_rpm_release"{print $3}' "$spec")
[[ $rev =~ ^[1-9][0-9]*$ ]]
abi=7.4.0-$rev-unstable
check() {
    local file=$1 prefix=$2 count=$3
    bash -n "$file"
    if [[ $(grep -Fo "$prefix$abi" "$file" | wc -l) != "$count" ||
          $(grep -Eo '7[.]4[.]0-[0-9]+-unstable' "$file" | wc -l) != "$count" ]]; then
        echo "Expected $count exact $abi checks in $file" >&2
        exit 1
    fi
}
check "$tree/build-with-devel.sh" 'test "$3" = ' 1
check "$tree/verify-touch-740.sh" '[[ $# == 3 && $3 == ' 1
check "$ctl/check-tree.sh" '$krel == ' 4
check "$ctl/verify-installed" '$krel == ' 1
echo "Source and deployment checks agree on $abi"
