#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# The generated mapper is also used for exact inverse checks after the link.
set -euo pipefail
assets=$(dirname "$(realpath "$0")")
(cd "$assets" && sha256sum --strict --quiet -c SHA256SUMS)
out=$(realpath -m "$1")
shift
image=$PWD/native-generated/uke-unified-boot-proof/boot/image
mapper=$image/prepare-android-device-mapper.sh
parent=$image/prepare-android-device-mapper-controllers.sh
test "$#" -gt 0 && test -f "$mapper" && test ! -L "$mapper" || exit 1
echo "47780f81a10d943e6cbe34927060ce44ae9a1731669e20fd04f258eaf1528990  $mapper" | sha256sum -c --strict
files=(netd-before.config netd-after.config waydroid-network.config)
for file in "$parent" "${files[@]/#/$image/}"; do
    [[ ! -e $file && ! -L $file ]]
done
cp -p -- "$mapper" "$parent"
# Only the resolved profile can promote nfnetlink_log. Require both link
# receipts, and retain the original module-only rule for the inherited seed.
guard=boot-recipe/tests/native-firewall-contract.sh
echo "ac7eed546ca777989b64a56048844caccc269ebe2f0ae663a2aec6ec499e1244  $guard" | sha256sum -c --strict
guard_copy=$(mktemp)
cp -p -- "$guard" "$guard_copy"
restore() {
    local rc=$?
    trap - EXIT
    cp -p -- "$guard_copy" "$guard" && cmp "$guard_copy" "$guard" && rm -f "$guard_copy" || rc=1
    if ((rc)); then
        cp -p -- "$parent" "$mapper" || exit 45
        rm -f -- "$parent" "${files[@]/#/$image/}"
    fi
    exit "$rc"
}
trap restore EXIT
trap 'exit 130' INT HUP TERM
sed -i -e '/^    case \$symbol in$/a\
        NETFILTER_NETLINK_LOG)\
            if grep -Fxq CONFIG_NETFILTER_XT_TARGET_NFLOG=y "$config"; then\
                grep -Fxq CONFIG_NETFILTER_NETLINK_LOG=y "$config"\
                for name in nfnetlink_log xt_NFLOG; do\
                    grep -Fxq "kernel/net/netfilter/$name.ko" "$(dirname "$config")/modules.builtin"\
                done\
            else\
                grep -Fxq CONFIG_NETFILTER_NETLINK_LOG=m "$config"\
            fi;;' \
    -e '/^            nf_nat) symbol=NF_NAT;;$/a\
            nfnetlink_log) symbol=NETFILTER_NETLINK_LOG;;' "$guard"
bash -n "$guard"
for file in "${files[@]}"; do install -m644 "$assets/$file" "$image/$file"; done
install -m755 "$assets/resolved-network.sh" "$mapper"
"$@"
bash "$assets/check-waydroid-network.sh" "$out/.config"
bash "$mapper" --verify "$out/.config"
for name in nfnetlink_log xt_NFLOG xt_u32; do
    grep -Fxq "kernel/net/netfilter/$name.ko" "$out/modules.builtin"
done
