#!/usr/bin/bash
set -Eeuo pipefail
[[ $# == 4 ]]
before=$(realpath "$1")
kconfig=$(realpath "$2")
patch=$(realpath "$3")
fixture=$(realpath "$4")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
path=sound/soc/codecs
mkdir -p "$work/$path"
cp "$before" "$work/$path/fs19xx.c"
cp "$kconfig" "$work/$path/Kconfig"
cd "$work"
git -c init.defaultBranch=senemos init -q
git apply --check --whitespace=error "$patch"
git apply --whitespace=error "$patch"
codec=$path/fs19xx.c
awk '
    /^config SND_SOC_FS19XX_UKE_QUALIFIED_GAIN$/ {found++; scope=1; next}
    /^config / {scope=0}
    scope && /^\tdefault n$/ {default_off++}
    END {if(found!=1 || default_off!=1)exit 1}
' "$path/Kconfig"
grep -q 'cur = (FS19XX_VOL_DEFAULT << 8)' "$codec"
test "$(grep -c 'uinfo->value.integer.max = fs19xx->volume_limit' "$codec")" = 1
test "$(grep -c 'if (val > fs19xx->volume_limit)' "$codec")" = 1
test "$(grep -c 'if (fs19xx->volume > fs19xx->volume_limit' "$codec")" = 1
{
    grep -E '^#define FS19XX_VOL_(DEFAULT|UKE_OEM)[[:space:]]' "$codec"
    awk '/^static int fs19xx_set_volume_reg\(/{p=1;n++} p{print} p&&/^}/{p=0} END{if(n!=1||p)exit 1}' "$codec"
    printf 'static void init_gain(struct fs19xx_priv *fs19xx, struct device *dev)\n{\n'
    awk '
        /^\tfs19xx->volume = FS19XX_VOL_DEFAULT;$/ {p=1;n++}
        p && /^\tmutex_init\(&fs19xx->lock\);$/ {p=0;next}
        p {print}
        END{if(n!=1||p)exit 1}
    ' "$codec"
    printf '}\n'
} > gain-ceiling.inc
for toolchain in gcc clang; do
    for qualifier in 0 1; do
        "$toolchain" -std=gnu11 -Wall -Wextra -Werror -O2 -DQUALIFIER="$qualifier" -I"$work" "$fixture" -o fixture
        ./fixture
        "$toolchain" -std=gnu11 -Wall -Wextra -Werror -O1 -g \
            -DQUALIFIER="$qualifier" -fsanitize=address,undefined -fno-sanitize-recover=all -I"$work" "$fixture" -o fixture
        ./fixture
    done
done
git apply --reverse --check --whitespace=error "$patch"
git apply --reverse "$patch"
cmp "$before" "$codec"
cmp "$kconfig" "$path/Kconfig"
