#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Compile the actual added classes and link the modified provider manifest.
set -Eeuo pipefail
umask 077
export LC_ALL=C GIT_NO_LAZY_FETCH=1 GIT_NO_REPLACE_OBJECTS=1
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE GIT_COMMON_DIR GIT_OBJECT_DIRECTORY
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1
[[ $# == 4 ]] || { echo "Usage: $0 REPO_PROJECTS BPFMT ANDROID_JAR D8_JAR" >&2;exit 2; }
src=$(cd "$(dirname "$0")/../../boot/session" && pwd)
projects=$(realpath -e "$1")
fmt=$(realpath -e "$2")
sdk=$(realpath -e "$3")
d8=$(realpath -e "$4")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
dir=packages/ExternalStorageProvider
mkdir -p "base/$dir/res/values" base/services/core classes dex owner
git --git-dir="$projects/frameworks/base.git" show HEAD:services/core/Android.bp >base/services/core/Android.bp
# Preserve upstream visibility-list indentation outside the modified group.
"$fmt" -o base/services/core/Android.bp >core.formatted
for file in Android.bp AndroidManifest.xml res/values/strings.xml;do
    git --git-dir="$projects/frameworks/base.git" show "HEAD:$dir/$file" >"base/$dir/$file"
done
for run in first second;do
    bash "$src/penguin-documents.sh" "$projects" "$run"
    (cd "$run";sha256sum --strict -c SHA256SUMS)
done
cmp first/SHA256SUMS second/SHA256SUMS
apply(){ git -C base apply --whitespace=error-all "$@" "$work/first/documents.patch"; }
apply
if apply --check 2>/dev/null;then exit 1;fi
app=base/$dir
"$fmt" -l "$app"/{,uke/}Android.bp base/services/core/uke/Android.bp >format.log
test ! -s format.log
"$fmt" -o base/services/core/Android.bp |sed '/^        ":uke_document_owner",$/d' |cmp - core.formatted
for f in DocumentLink.java DocumentSlot.java SharedDocuments.java;do cmp "$src/storage/$f" "$app/uke/$f";done
javac --release 17 -Xlint:all -Werror -d tests "$app/uke/DocumentSlot.java" \
    "$src/../../tests/session/DocumentSlotTest.java"
timeout -k 1 10 java -ea -cp tests org.senemos.storage.DocumentSlotTest
javac --release 17 -encoding UTF-8 -Xlint:all -Werror -cp "$sdk" -d classes "$app"/uke/*.java
cmp "$src/storage/HostedDocumentGrant.java" base/services/core/uke/HostedDocumentGrant.java
grep -Fqx '        ":uke_document_owner",' base/services/core/Android.bp
javac --release 17 -encoding UTF-8 -Xlint:all -Werror -cp "$sdk" -d classes base/services/core/uke/*.java
java -cp "$d8" com.android.tools.r8.D8 --min-api 35 --map-diagnostics warning error \
    --lib "$sdk" --output owner classes/com/android/server/uke/*.class
dexdump owner/classes.dex >owner.txt
grep -Fq "'Lcom/android/server/uke/HostedDocumentGrant;'" owner.txt
java -cp "$d8" com.android.tools.r8.D8 --min-api 35 --map-diagnostics warning error \
    --lib "$sdk" --output dex classes/org/senemos/storage/*.class
dexdump dex/classes.dex >classes.txt
grep -Fq "'Lorg/senemos/storage/SharedDocuments;'" classes.txt
grep -Fq "'Lorg/senemos/storage/DocumentLink;'" classes.txt
aapt2 compile --dir "$app/res" -o res.zip
aapt2 link -I "$sdk" --manifest "$app/AndroidManifest.xml" -o manifest.apk res.zip
aapt2 dump xmltree manifest.apk --file AndroidManifest.xml >tree
grep -Fq 'org.senemos.storage.SharedDocuments' tree
grep -Fq 'org.senemos.storage.documents' tree
sha256sum dex/classes.dex owner/classes.dex
apply -R
apply --check
echo "PASS reversible provider patch, Blueprint formatting, API classes, DEX and linked manifest"
