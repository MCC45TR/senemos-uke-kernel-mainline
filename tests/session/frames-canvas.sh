#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Run only from the private directory produced by prepare-art.sh --canvas.
set -Eeuo pipefail
mounts=()
if [[ ( $# == 2 || $# == 3 ) && $1 == --handoff && -S $2 ]]; then
    exec 3>&1
    mounts=(--as-pid-1 --info-fd 3 --ro-bind "$2" /dev/uke-host/windows)
    if [[ $# == 3 ]]; then
        [[ -f $3 ]] || exit 2
        mounts+=(--ro-bind "$3" /dev/uke-host/request)
    fi
    # The test runtime requires a numeric argument. Mode h ignores it.
    set -- 3
fi
[[ $# == 1 && $1 =~ ^[0-9]+$ ]] || exit 2
ulimit -c 0
here=$(cd -- "$(dirname -- "$0")" && pwd)
a=/apex/com.android.art
b=$a/javalib
bc=$b/core-oj.jar:$b/core-libart.jar:$b/okhttp.jar:$b/bouncycastle.jar:$b/apache-xml.jar:/apex/com.android.i18n/javalib/core-icu4j.jar:/apex/com.android.conscrypt/javalib/conscrypt.jar
for jar in framework framework-graphics framework-location ext telephony-common voip-common \
        ims-common framework-ondeviceintelligence-platform WfdCommon; do
    bc+=:/system/framework/$jar.jar
done
# The read-only metadata file belongs to the current unprivileged user,
# mapped to UID 0 solely inside Bubblewrap's new user namespace.
exec timeout -k 2 25 bwrap --unshare-all --uid 0 --gid 0 --die-with-parent --clearenv \
    --ro-bind "$here/qemu-aarch64-static" /qemu --ro-bind "$here/apex" /apex \
    --ro-bind "$here/generated" /linkerconfig \
    --ro-bind "$here/system" /system \
    --dev /dev "${mounts[@]}" --ro-bind "$here/abi" /dev/__properties__ --proc /proc --tmpfs /tmp --tmpfs /data --dir /data/dalvik-cache --ro-bind "$here/app" /data/local/tmp \
    --setenv ANDROID_ROOT /system --setenv ANDROID_ART_ROOT "$a" --setenv ANDROID_DATA /data \
    --setenv ANDROID_I18N_ROOT /apex/com.android.i18n --setenv ANDROID_TZDATA_ROOT /apex/com.android.tzdata \
    --setenv TZ UTC --setenv TMPDIR /tmp --setenv BOOTCLASSPATH "$bc" \
    -- /qemu /system/bin/canvas-test "$1" -Xint -Xms16m -Xmx256m -Xnorelocate -Xbootclasspath:"$bc" \
    -Djava.class.path=/data/local/tmp/classes.dex:/data/local/tmp/tests.dex -Djava.library.path=/data/local/tmp
