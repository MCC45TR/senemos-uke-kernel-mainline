#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C GIT_CONFIG_NOSYSTEM=1 GIT_CONFIG_GLOBAL=/dev/null
umask 077
here=$(cd "$(dirname "$0")/../.." && pwd)
tool=$here/tools/build/review-android-mainline.sh
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
git init -q -b base history
cd history
git config user.name 'Source comparison fixture'
git config user.email fixture@example.invalid
commit() { git add -A; git commit -qm "$1"; }
for path in overlap stable-identical discarded reverted; do echo base > "$path"; done
seq 14 > independent
commit base
git switch -qc stable
echo stable > overlap
echo shared > stable-identical
sed -i 's/^14$/stable/' independent
commit stable
git switch -qc imported base
echo upstream > reverted
echo upstream > upstream-only
commit imported
git switch -qc android
echo base > reverted
echo android > overlap
echo shared > stable-identical
sed -i 's/^1$/android/' independent
printf 'one\ntwo\n' > new
chmod +x new
rm discarded
commit android
git show-ref > ../before
cd ..
bash "$tool" history base imported android stable result
git -C history show-ref | cmp before -
[[ -z $(git -C history status --porcelain) ]]
awk -F '\t' '
    NR>1 {seen[$1]=$5}
    END {exit !(length(seen)==6 && seen["new"]=="same-input" &&
        seen["discarded"]=="same-input" && seen["independent"]=="text-clean" &&
        seen["overlap"]=="conflict" && seen["stable-identical"]=="identical" &&
        seen["reverted"]=="identical")}' result/files.tsv
awk -F '\t' '
    NR>1 {plus+=$6; minus+=$5}
    END {exit !(plus==6 && minus==5 && NR==7)}' result/hunks.tsv
if bash "$tool" history base imported android stable result 2>/dev/null; then exit 1; fi
if bash "$tool" history imported imported android stable invalid 2>/dev/null || [[ -e invalid ]]; then exit 1; fi
bash "$tool" history base imported imported stable empty
[[ $(wc -l < empty/hunks.tsv) == 1 && $(wc -l < empty/files.tsv) == 1 ]]

# Join an actual Git delta, a second archive copy and an unrelated patch
# against the same text review. No scripts from the archive may execute.
overlay=$here/tools/build/review-android-overlays.sh
mkdir -p rpm/{SOURCES,SPECS} layer
git -C history diff --no-renames imported android -- discarded new overlap >rpm/SOURCES/change.patch
cp rpm/SOURCES/change.patch layer/copy.patch
git -C history diff --no-renames base imported -- upstream-only >layer/other.diff
echo 'touch unexpected' >layer/run.sh
chmod +x layer/run.sh
tar -cJf rpm/SOURCES/layer.tar.xz layer
echo 'Name: example' >rpm/SPECS/example.spec
for file in rpm/{SPECS,SOURCES}/*; do
    printf '%s\t%s\n' "${file##*/}" "$(sha256sum <"$file" | cut -d' ' -f1)"
done >rpm/submitted-members.tsv
pin=$(sha256sum <rpm/submitted-members.tsv | cut -d' ' -f1)
bash "$overlay" result/files.tsv rpm "$pin" joined
[[ ! -e unexpected && $(wc -l <joined/patches.tsv) == 3 && $(wc -l <joined/overlap.tsv) == 7 ]]
awk -F '\t' 'NR>1 {
        hit=($1=="new" || $1=="overlap" || $1=="discarded")
        if ($7!=2*hit || $8!=hit) exit 1
    } END {if (NR!=7) exit 1}' joined/files.tsv
bash "$overlay" empty/files.tsv rpm "$pin" none
[[ $(wc -l <none/overlap.tsv) == 1 && $(wc -l <none/files.tsv) == 1 ]]
if bash "$overlay" result/files.tsv rpm "$pin" joined 2>/dev/null; then exit 1; fi
if bash "$overlay" result/files.tsv rpm "$(printf '%064d' 0)" wrong 2>/dev/null || [[ -e wrong ]]; then exit 1; fi
echo changed >>rpm/SOURCES/change.patch
if bash "$overlay" result/files.tsv rpm "$pin" changed 2>/dev/null || [[ -e changed ]]; then exit 1; fi
