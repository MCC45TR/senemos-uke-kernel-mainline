#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Exercise the same retention filter emitted in the kernel RPM.
set -Eeuo pipefail
export LC_ALL=C
renderer=$(realpath -e "$(dirname "$0")"/../../packaging/rpm/kernel/verify-axion-builtins.sh)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
cat > parent <<'SPEC'
Source647: uke-axion-memory-738.tar.xz
%check
retained_modules=$camera_streams/retained-modules-with-camera-builtins.txt
bash native-generated/o82-ambient/retain-modules.sh "%{buildroot}/usr/lib/modules/%{krel}/kernel" "$retained_modules"
%files
SPEC
bash "$renderer" parent generated
reject() {
    if "$@" >rejected.log 2>&1; then
        echo "Unexpected success for $*" >&2
        exit 1
    fi
}
reject bash "$renderer" generated repeated
sed '/^Source647:/d' parent >missing
reject bash "$renderer" missing nomarker
sed '/^bash /p' parent >duplicate
reject bash "$renderer" duplicate twice
sed -n '/^retained_modules=\$camera_streams/,/^retained_modules=\$axion_loadable/p' generated |
    sed 's@%{buildroot}/usr/lib/modules/%{krel}@deployed@g;s@%{_uke_out}@linked@g' >proof
grep -Fxq 'retained_modules=$axion_loadable' proof
export camera_streams=$work
mkdir -p deployed/kernel/lib/crypto linked
legacy=retained-modules-with-camera-builtins.txt
printf '%s\n' drivers/net/test.ko lib/crypto/libchacha.ko net/ipv4/ip_tunnel.ko >"$legacy"
printf '%s\n' CONFIG_WIREGUARD=y CONFIG_NET_IP_TUNNEL=y CONFIG_CRYPTO_LIB_CHACHA=y >linked/.config
cp linked/.config deployed/config
printf '%s\n' kernel/lib/crypto/libchacha.ko kernel/net/ipv4/ip_tunnel.ko >linked/modules.builtin
cp linked/modules.builtin deployed/modules.builtin
bash -eu proof >/dev/null
cmp <(head -1 "$legacy") retained-modules-with-axion-builtins.txt
for file in linked/.config deployed/config linked/modules.builtin deployed/modules.builtin "$legacy"; do
    cp "$file" before
    for key in 'CHACHA\|chacha' 'IP_TUNNEL\|ip_tunnel'; do
        sed "/$key/d" before >"$file"
        reject bash -eu proof
    done
    mv before "$file"
done
touch deployed/kernel/lib/crypto/libchacha.ko.zst
reject bash -eu proof
echo "Verified built-in WireGuard dependencies and retained loadable list"
