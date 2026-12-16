#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Offline recipe check. Do not invoke the kernel's top-level SRPM target.
set -Eeuo pipefail
umask 077
cd "$(dirname "$0")/../.."
spec=packaging/rpm/session/uke-android-session.spec
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
rpmspec --target aarch64 -P "$spec" > "$tmp/expanded"
readarray -t products < <(rpmspec --target aarch64 -q --rpms --queryformat \
    '%{NAME} %{VERSION} %{RELEASE} %{ARCH}\n' "$spec")
[[ ${#products[@]} == 1 ]]
read -r product version release arch <<< "${products[0]}"
[[ $product == uke-android-session && $arch == aarch64 && $release == "1$(rpm -E '%{?dist}')" ]]
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]
commit=$(awk '$1 == "%global" && $2 == "commit" {print $3}' "$spec")
[[ $commit =~ ^[a-f0-9]{40}$ ]]
prefix=https://raw.githubusercontent.com/MCC45TR/senemos-uke-kernel-mainline/$commit/
files=(LICENSE boot/session/{frontend.cpp,frontend.hpp,seat.hpp,supervisor.hpp,control.hpp,presentation.hpp,frame-channel.hpp,frames.hpp,views.hpp,contacts.hpp})
readarray -t urls < <(awk '/^Source[0-9]+:/ {print $2}' "$tmp/expanded")
[[ ${#urls[@]} == ${#files[@]} ]]
for i in "${!files[@]}"; do
    path=${files[i]}
    [[ ${urls[i]} == "$prefix$path" ]]
    git show "$commit:$path" > "$tmp/${path##*/}"
    cmp "$tmp/${path##*/}" "$path"
done
grep -Fq "std::puts(\"$product $version\");" "$tmp/frontend.cpp"
(
    cd "$tmp"
    sed -n '/^sha256sum --strict -c - /,/^DIGESTS$/p' expanded | sed '1d;$d' > sums
    sha256sum "${files[@]##*/}" | cmp - sums
    sha256sum --strict -c sums
)
echo "PASS $product $version single $arch recipe and pinned source files"
