#!/usr/bin/bash
set -Eeuo pipefail
export LC_ALL=C
assets=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
source_spec=$(realpath -e "${1:?approved .51 cumulative spec}")
parent=${2:?signed .51 build identifier}
output=${3:?new .52 spec}
[[ "$parent" =~ ^[0-9]+$ && ! -e "$output" ]]
[[ $(grep -Fxc '%global normal_rpm_release 51' "$source_spec") == 1 ]]
[[ $(grep -Ec '^%global normal_parent_copr [0-9]+$' "$source_spec") == 1 ]]
[[ $(grep -Fx '%check' "$source_spec" | wc -l) == 1 ]]
preview=$(mktemp)
trap 'unlink "$preview"' EXIT
unlink "$preview"
bash "$assets/compose-spec.sh" "$source_spec" 463 "$preview"
awk -v parent="$parent" '
    /^%global normal_rpm_release 51$/ { $0="%global normal_rpm_release 52" }
    /^%global normal_parent_copr / { $0="%global normal_parent_copr " parent }
    { print }
    /^%check$/ {
        print "bash native-generated/o82-ambient/retain-modules.sh \"%{buildroot}/usr/lib/modules/%{krel}/kernel\""
    }
    /^%changelog$/ {
        print "* Sun Nov 22 2026 Uke Linux Maintainers - 7.3.5-52"
        print "- Expose the fitted O82 factory ICC and add SSC-driven ambient white balance."
        print "- Require every inherited kernel module to remain in the package."
        print ""
    }
' "$preview" > "$output"
