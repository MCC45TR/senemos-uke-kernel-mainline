#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Add a provider inside ExternalStorageProvider in a hosted tree.
set -Eeuo pipefail
umask 077
export LC_ALL=C GIT_NO_LAZY_FETCH=1 GIT_NO_REPLACE_OBJECTS=1
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE GIT_COMMON_DIR GIT_OBJECT_DIRECTORY
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1
[[ $# == 2 ]] || { echo "Usage: $0 REPO_PROJECTS NEW_DIRECTORY" >&2;exit 2; }
src=$(cd "$(dirname "$0")" && pwd)
base=$(realpath -e "$1/frameworks/base.git")
out=$(realpath -e "$(dirname "$2")")/$(basename "$2")
[[ ! -e $out && ! -L $out ]]
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
dir=packages/ExternalStorageProvider
mkdir -p "$dir" services/core
git --git-dir="$base" show HEAD:services/core/Android.bp >services/core/Android.bp
for file in Android.bp AndroidManifest.xml;do
    git --git-dir="$base" show "HEAD:$dir/$file" >"$dir/$file"
done
sha256sum --strict -c - <<PINS
a283b859cb2d1fa9222f4dca3577c331cb48a09edf72b2764e3922128050afc0  services/core/Android.bp
9ec233453456337d5cefb7b4a75a20a1d03511256024b51fece56dbe99291ff6  $dir/Android.bp
7972bd2c8bda2781e6075f9997ebcf449754fb36daeb0ed1e043739a5b8ed3ff  $dir/AndroidManifest.xml
PINS
git init -q --template=
git add -f "$dir" services/core/Android.bp
mkdir services/core/uke
cp "$src"/{storage/HostedDocumentGrant.java,../../LICENSE} services/core/uke/
cat >services/core/uke/Android.bp <<'BP'
license {
    name: "uke_document_owner_license",
    license_kinds: ["SPDX-license-identifier-MIT"],
    license_text: ["LICENSE"],
}

filegroup {
    name: "uke_document_owner",
    licenses: ["uke_document_owner_license"],
    srcs: ["HostedDocumentGrant.java"],
    visibility: ["//frameworks/base/services/core:__pkg__"],
}
BP
sed -i '/^        ":services.core-sources",$/a\        ":uke_document_owner",' services/core/Android.bp
mkdir "$dir/uke"
cp "$src"/{storage/DocumentLink.java,storage/DocumentSlot.java,storage/SharedDocuments.java,../../LICENSE} "$dir/uke/"
cat >"$dir/uke/Android.bp" <<'BP'
license {
    name: "uke_documents_license",
    license_kinds: ["SPDX-license-identifier-MIT"],
    license_text: ["LICENSE"],
}

filegroup {
    name: "uke_documents_sources",
    licenses: ["uke_documents_license"],
    srcs: [
        "DocumentLink.java",
        "DocumentSlot.java",
        "SharedDocuments.java",
    ],
    visibility: ["//frameworks/base/packages/ExternalStorageProvider:__pkg__"],
}
BP
sed -i '/^    srcs: \[$/a\        ":uke_documents_sources",' "$dir/Android.bp"
cat >provider <<'XML'
        <provider
            android:name="org.senemos.storage.SharedDocuments"
            android:authorities="org.senemos.storage.documents"
            android:directBootAware="false"
            android:exported="true"
            android:grantUriPermissions="true"
            android:permission="android.permission.MANAGE_DOCUMENTS">
            <intent-filter>
                <action android:name="android.content.action.DOCUMENTS_PROVIDER" />
            </intent-filter>
        </provider>
XML
sed -i '/^    <application .*>$/r provider' "$dir/AndroidManifest.xml"
git add -N -f "$dir/uke" services/core/uke
git diff --no-ext-diff --no-textconv --src-prefix=a/ --dst-prefix=b/ -- "$dir" services/core >documents.patch
grep -Fqx '+        ":uke_document_owner",' documents.patch
grep -Fqx '+        ":uke_documents_sources",' documents.patch
grep -Fqx '+            android:authorities="org.senemos.storage.documents"' documents.patch
mkdir "$out"
cp documents.patch "$out/"
(cd "$out";sha256sum documents.patch >SHA256SUMS)
