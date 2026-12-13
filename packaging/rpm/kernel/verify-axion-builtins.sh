#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# WireGuard moves two inherited modules into the image on the shared kernel.
# Check the built and installed kernel before narrowing the loadable list.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 2 && -s $1 && ! -e $2 && ! -L $2 ]]
scratch=$(mktemp -d)
trap 'rm -f "$scratch/guard" "$scratch/spec"; rmdir "$scratch"' EXIT
cat >"$scratch/guard" <<'RPM'
# Verify the WireGuard dependencies promoted by the shared kernel.
axion_installed="%{buildroot}/usr/lib/modules/%{krel}"
for option in CONFIG_WIREGUARD=y CONFIG_NET_IP_TUNNEL=y CONFIG_CRYPTO_LIB_CHACHA=y; do
    grep -Fx "$option" "%{_uke_out}/.config"
    grep -Fx "$option" "$axion_installed/config"
done
for built_in in lib/crypto/libchacha.ko net/ipv4/ip_tunnel.ko; do
    grep -Fx "kernel/$built_in" "%{_uke_out}/modules.builtin"
    grep -Fx "kernel/$built_in" "$axion_installed/modules.builtin"
    grep -Fx "$built_in" "$retained_modules"
    for suffix in '' .zst .xz .gz; do
        test ! -e "$axion_installed/kernel/$built_in$suffix"
    done
done
axion_loadable="$camera_streams/retained-modules-with-axion-builtins.txt"
LC_ALL=C sort -cu "$retained_modules"
awk '$0 != "lib/crypto/libchacha.ko" && $0 != "net/ipv4/ip_tunnel.ko"' "$retained_modules" > "$axion_loadable"
test "$(wc -l < "$retained_modules")" -eq "$((2 + $(wc -l < "$axion_loadable")))"
retained_modules=$axion_loadable
RPM
awk -v guard="$scratch/guard" '
    /^Source647: uke-axion-memory-738[.]tar[.]xz$/ {source++}
    /^%check$/ {check++}
    /^%files/ {files++}
    /axion_loadable/ {exit 1}
    /^retained_modules=\$camera_streams\/retained-modules-with-camera-builtins[.]txt$/ {legacy++}
    /^bash native-generated\/o82-ambient\/retain-modules[.]sh / {
        if (source != 1 || check != 1 || files || legacy != 1 || seen++) exit 1
        if ($0 != "bash native-generated/o82-ambient/retain-modules.sh \"%{buildroot}/usr/lib/modules/%{krel}/kernel\" \"$retained_modules\"") exit 1
        while ((r = getline line < guard) > 0) print line
        if (r < 0 || close(guard)) exit 1
    }
    {print}
    END {if (seen != 1 || source != 1 || check != 1 || legacy != 1) exit 1}
' "$1" >"$scratch/spec"
install -m644 "$scratch/spec" "$2"
