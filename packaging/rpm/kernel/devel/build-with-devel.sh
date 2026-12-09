#!/usr/bin/bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail

[[ $# -ge 5 ]]
kernel=$(realpath -e -- "$1")
output=$2
release=$3
devel=$4
shift 4

"$@"

[[ $(cat "$output/include/config/kernel.release") == "$release" ]]
[[ ! -e $devel && ! -L $devel ]]
# The headers must come from the source tree while the build layers are active.
(
    cd -- "$output"
    srctree=$kernel SRCARCH=arm64 CC=clang HOSTCC=clang \
        bash "$kernel/scripts/package/install-extmod-build" "$devel"
)
install -m644 -- "$output/.config" "$devel/.config"
install -Dm644 -- "$kernel/tools/include/uapi/linux/module_signature.h" \
    "$devel/tools/include/uapi/linux/module_signature.h"
install -m755 -- "$(dirname -- "$0")/prepare-host.sh" "$devel/prepare-host"

# The development RPM carries target data. Its helper builds programs for the workstation.
find "$devel" \( -name '*.py' -o -name '*.py.*' -o -name '*.pyc' -o -name '*.pyo' -o -name __pycache__ \) -delete
while IFS= read -r -d '' item; do
    prefix=
    IFS= read -r -n 4 prefix < "$item" || :
    case $prefix in
        $'\177ELF') rm -- "$item" ;;
        '#!'*)
            IFS= read -r interpreter < "$item" || :
            if [[ $interpreter == *python* || $interpreter == *pypy* ]]; then
                rm -- "$item"
            fi
            ;;
    esac
done < <(find "$devel/scripts" -type f -perm /111 -print0)
# The upstream export also carries links to optional documentation tools.
find "$devel" -xtype l -delete
[[ -z $(find "$devel" -type l -lname '/*' -print -quit) ]]
find "$devel" -type d -exec chmod a+rx {} +
find "$devel" -type f -exec chmod a+r {} +
find "$devel" -type f -print0 | xargs -0 -r file --brief |
    awk '/^ELF / { print; found=1 } END { exit found }'
test -s "$devel/Module.symvers"
test -s "$devel/scripts/mod/elfconfig.h"
test -s "$devel/scripts/mod/devicetable-offsets.h"
test -s "$devel/scripts/module.lds"
