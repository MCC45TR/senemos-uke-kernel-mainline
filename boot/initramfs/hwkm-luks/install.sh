#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
dir=$(dirname "$(realpath -e "$0")")
root=$(realpath -e "$1")
[[ $root != / && -f $root/usr/libexec/uke-root-guard && ! -e $root/usr/libexec/uke-hwkm-luks ]]
cd "$dir"
clang++ -std=c++20 -Wall -Wextra -Werror -O2 -ffile-prefix-map="$PWD"=. \
    -I../driver hwkm-luks.cpp provider.cpp -l:libcryptsetup.so.12 -o ../uke-hwkm-luks
readelf -h ../uke-hwkm-luks | grep -Eq 'Machine: +AArch64$'
clang++ -std=c++20 -Wall -Wextra -Werror -O2 -ffile-prefix-map="$PWD"=. -DUKE_HWKM_OFFLINE \
    -I../driver hwkm-luks.cpp provider.cpp -l:libcryptsetup.so.12 -o ../uke-hwkm-offline
readelf -h ../uke-hwkm-offline | grep -Eq 'Machine: +AArch64$'
/usr/lib/dracut/dracut-install -D "$root" -l "$dir/../uke-hwkm-luks" /usr/libexec/uke-hwkm-luks
/usr/lib/dracut/dracut-install -D "$root" -l -a /usr/sbin/dmsetup /usr/bin/ln
for rule in 10-dm 13-dm-disk 95-dm-notify; do
    path=usr/lib/udev/rules.d/$rule.rules
    if [[ -e $root/$path ]]; then cmp "/$path" "$root/$path"; else install -Dm644 "/$path" "$root/$path"; fi
done
install -Dm755 uke-hwkm-root "$root/usr/libexec/uke-hwkm-root"
install -Dm755 uke-hwkm-generator "$root/usr/lib/systemd/system-generators/uke-hwkm-generator"
[[ -x $root/usr/libexec/uke-hwkm-luks && -e $root/usr/lib64/libcryptsetup.so.12 ]]
