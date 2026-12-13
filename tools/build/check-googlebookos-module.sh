#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
export LC_ALL=C

if [[ $# != 2 ]]; then
    printf 'Usage: %s KERNEL_OUT MODULE.ko\n' "$0" >&2
    exit 64
fi

out=$(realpath -e -- "$1")
module=$(realpath -e -- "$2")
release_path=$out/include/config/kernel.release
[[ -e $release_path ]] || release_path=$out/kernel.release
release=$(<"$release_path")
[[ $release =~ ^[0-9]+\.[0-9]+\.[0-9]+-googlebookos$ && -s $out/Module.symvers ]]

vermagic=$(modinfo -F vermagic "$module")
signature_key=$(modinfo -F sig_key "$module")
if [[ ${vermagic%% *} != "$release" || -z $signature_key ]]; then
    printf 'Module must target %s and carry a signature. Found vermagic: %s\n' "$release" "$vermagic" >&2
    exit 1
fi

extended_module_versions() (
    set -e
    work=$(mktemp -d)
    trap 'rm -rf -- "$work"' EXIT
    case $module in
        *.zst) zstd -qdc -- "$module" > "$work/input" ;;
        *.xz) xz -dc -- "$module" > "$work/input" ;;
        *.gz) gzip -dc -- "$module" > "$work/input" ;;
        *) ln -s -- "$module" "$work/input" ;;
    esac
    readelf -h "$work/input" > "$work/header"
    grep -Eq '^  Machine:[[:blank:]]+AArch64$' "$work/header"
    grep -Eq '^  Data:.*little endian$' "$work/header"
    objcopy -I elf64-little --dump-section "__version_ext_names=$work/names" \
        --dump-section "__version_ext_crcs=$work/crcs" "$work/input" "$work/copy"
    [[ -s $work/names && -s $work/crcs ]]
    [[ $(tail -c 1 "$work/names" | od -An -tu1 | tr -d ' ') == 0 ]]
    mapfile -d '' -t names < "$work/names"
    od -An -v -w4 -tx4 --endian=little "$work/crcs" > "$work/crc-lines"
    mapfile -t crcs < "$work/crc-lines"
    (( ${#names[@]} == ${#crcs[@]} && $(stat -c %s "$work/crcs") == 4 * ${#names[@]} ))
    for i in "${!names[@]}"; do
        printf '0x%s %s\n' "${crcs[i]# }" "${names[i]}"
    done
)

config=$out/.config
[[ -f $config ]] || config=$out/config
if [[ -f $config ]] && grep -Fxq 'CONFIG_EXTENDED_MODVERSIONS=y' "$config"; then
    versions=$(extended_module_versions)
else
    versions=$(modprobe --show-modversions "$module")
fi

# The kernel verifies the signature and module dependencies during loading.
awk '
    FNR == NR { provided[$2] = tolower($1); next }
    {
        if ($2 == "module_layout")
            layout = 1
        if (NF != 2 || !($2 in provided) || tolower($1) != provided[$2]) {
            printf "Module symbol version mismatch: %s\n", $2 > "/dev/stderr"
            failed = 1
        }
    }
    END {
        if (!layout)
            print "Module lacks a versioned module_layout import." > "/dev/stderr"
        exit (failed || !layout)
    }
' "$out/Module.symvers" - <<< "$versions"
printf 'Module release and imported symbol CRCs match %s.\n' "$release"
