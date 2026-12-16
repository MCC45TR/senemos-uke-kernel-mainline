#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Run only from the private directory produced by prepare-art.sh.
set -Eeuo pipefail
[[ $# == 2 && $1 =~ ^[0-9]+$ && ( $2 == windows || $2 == outputs ) ]] || exit 2
here=$(cd -- "$(dirname -- "$0")" && pwd)
a=/apex/com.android.art
b=$a/javalib
bc=$b/core-oj.jar:$b/core-libart.jar:$b/okhttp.jar:$b/bouncycastle.jar:$b/apache-xml.jar:/apex/com.android.i18n/javalib/core-icu4j.jar:/apex/com.android.conscrypt/javalib/conscrypt.jar
exec timeout -k 2 25 bwrap --unshare-all --die-with-parent --clearenv \
    --ro-bind "$here/qemu-aarch64-static" /qemu --ro-bind "$here/apex" /apex \
    --ro-bind "$here/generated" /linkerconfig \
    --ro-bind "$here/system" /system \
    --dev /dev --proc /proc --tmpfs /tmp --tmpfs /data --dir /data/dalvik-cache --ro-bind "$here/app" /data/local/tmp \
    --setenv ANDROID_ROOT /system --setenv ANDROID_ART_ROOT "$a" --setenv ANDROID_DATA /data \
    --setenv ANDROID_I18N_ROOT /apex/com.android.i18n --setenv ANDROID_TZDATA_ROOT /apex/com.android.tzdata \
    --setenv TZ UTC --setenv TMPDIR /tmp --setenv BOOTCLASSPATH "$bc" \
    -- /qemu "$a/bin/dalvikvm64" -Xint -Xms16m -Xmx192m -Xnorelocate -Xbootclasspath:"$bc" -Djava.library.path=/data/local/tmp \
    -cp /data/local/tmp/classes.dex:/data/local/tmp/tests.dex org.senemos.session.SessionPeer "$@"
