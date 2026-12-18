#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Refresh the dispatch and capture LP reader in an existing
# 7.3.9-8 PenguinOS source tree without reverting its provisioning stack.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 4 && $EUID != 0 && $3 =~ ^[0-9a-f]{64}$ ]] || {
    echo "Usage: $0 RPM_TOPDIR PREPARED_INPUTS SUMS_SHA256 NEW_DIR" >&2
    exit 2
}
repo=$(cd "$(dirname "$0")/../.." && pwd)
top=$(realpath -e "$1")
prepared=$(realpath -e "$2")
out=$(realpath -e "$(dirname "$4")")/$(basename "$4")
[[ ! -e $out && ! -L $out ]]
work=$(mktemp -d "$out.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cd "$work"
export GIT_CEILING_DIRECTORIES=$work
spec=senemos-uke-linux-kernel-mainline-dev.spec
recipe=senemos-uke-boot-recipe.tar.xz
producer=uke-shared-senemos-producer.tar.xz
layer=uke-axion-memory-738
old_commit=c5fd04293a497dad236639519d9f27b26d67ce78
old_producer=7f2b3439d71ae5dfae029c0c2f4660090db0a6e543379e5a7049537fabcaee4b
old_layer=1041bf468be27a5b65b5d61fd8a2d6361a39d65ed0f76b5500c40c468808140a
digest(){ sha256sum <"$1" |cut -d' ' -f1; }
mkdir SPECS old next result
cp "$top/SPECS/$spec" SPECS/
cp "$top/SOURCES/"{"$recipe",boot-payload.json,"$producer","$layer.tar.xz"} .
sha256sum -c --strict --quiet - <<PINS
27fdcd7f36e55701f51ec0306150118d49c6ceaad629eaea4ef94a87f8b0f874  $recipe
5304c72aa37696c545456236ef01474b78122d60e0f32d2f08971431d5ca942d  boot-payload.json
$old_producer  $producer
$old_layer  $layer.tar.xz
PINS
cp "$prepared/SHA256SUMS" reviewed
[[ $(digest reviewed) == "$3" ]]
for f in "$producer" "$layer.tar.xz";do
    cp "$prepared/$f" result/
    grep -Fxq "$(digest "result/$f")  $f" reviewed
    tar -xJpf "$f" -C old
    tar -xJpf "result/$f" -C next
done
rev=$(<next/source-commit)
[[ $rev =~ ^[0-9a-f]{40}$ && $(<old/source-commit) == "$old_commit" ]]
git -C "$repo" merge-base --is-ancestor "$old_commit" "$rev"
# Only the dispatcher, the shared reader and the two matching patch
# contexts may differ. Compare the rest including the original stage script.
for f in boot/initramfs/uke-boot-dispatch.cpp boot/image/provision/android-super.hpp;do
    git -C "$repo" show "$rev:$f" |cmp - "next/$f"
    install -Dm644 "next/$f" "old/$f"
done
cp next/source-commit old/
(cd "next/$layer";sha256sum --strict --quiet -c SHA256SUMS)
cp "next/$layer/"{SHA256SUMS,shared.patch,services.patch} "old/$layer/"
diff -qr old next
tar -xJpf "$recipe"
cmp boot-recipe/lock.json boot-payload.json
(
    cd boot-recipe
    verify(){
        jq -er '.source_assets[] | .sha256+"  "+.path' lock.json |sha256sum --strict --quiet -c -
    }
    verify
    for f in android-super.hpp android-capture.hpp gpt-capture.cpp;do
        p=src/boot/provision/$f
        [[ -f $p && ! -L $p ]]
        git -C "$repo" show "$rev:boot/image/provision/$f" >"$p"
        jq -e --arg p "$p" --arg h "$(digest "$p")" '
            if ([.source_assets[]|select(.path==$p)]|length)!=1 then error("missing or duplicate LP asset")
            else (.source_assets[]|select(.path==$p).sha256)=$h end' lock.json >updated
        mv updated lock.json
    done
    cmp src/boot/provision/android-super.hpp ../next/boot/image/provision/android-super.hpp
    verify
    # The two GPT helpers use C++17 even when the dispatcher uses C++20.
    g++ -std=c++17 -O2 -Wall -Wextra -Werror -fsyntax-only \
        src/boot/provision/gpt-{capture,write}.cpp tests/provision-gpt.cpp
)
cp boot-recipe/lock.json result/boot-payload.json
tar --sort=name --format=gnu --mtime=@0 --owner=0 --group=0 --numeric-owner \
    -cf - boot-recipe |xz -T1 -6 >"result/$recipe"
grep -Fxq 'Version: 7.3.9' "SPECS/$spec"
grep -Fxq '%global normal_rpm_release 8' "SPECS/$spec"
grep -Fxq 'Source644: uke-shared-penguin-inputs.tar.xz' "SPECS/$spec"
for pin in "$old_producer" "$old_layer" "$old_commit";do
    [[ $(grep -Fc "$pin" "SPECS/$spec") == 1 ]]
done
sed -e "s/$old_producer/$(digest "result/$producer")/" \
    -e "s/$old_layer/$(digest "result/$layer.tar.xz")/" \
    -e "s/$old_commit/$rev/" "SPECS/$spec" >updated.spec
bash "$repo/tools/build/penguin-kernel-date.sh" updated.spec
diff -u --label "a/SPECS/$spec" --label "b/SPECS/$spec" "SPECS/$spec" updated.spec \
    >result/dispatch.patch || [[ $? == 1 ]]
git apply --check result/dispatch.patch
(cd result;sha256sum "$recipe" boot-payload.json "$producer" "$layer.tar.xz" dispatch.patch >SHA256SUMS)
mv -nT result "$out"
[[ ! -d result ]]
