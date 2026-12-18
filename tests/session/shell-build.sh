#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Check the hosted Soong filegroup in isolation. This is not a SystemUI build.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 2 ]] || { echo "Usage: $0 ANDROID_17_JAR D8_JAR" >&2; exit 2; }
: "${JAVA_HOME:?provide the host JDK}"
sdk=$(realpath -e -- "$1")
d8=$(realpath -e -- "$2")
src=$(cd -- "$(dirname -- "$0")" && pwd)
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$src/../../boot/session"
sed -n '/name: "uke_hosted_shell_sources",/,/^}/s/^[[:space:]]*"\([^"]*\.java\)",$/\1/p' \
    Android.bp | sort > "$tmp/list"
printf '%s\n' android/*.java platform/*.java | sort | cmp - "$tmp/list"
readarray -t files < "$tmp/list"
javac=("$JAVA_HOME/bin/javac" --release 17 -Xlint:all -Werror)
"${javac[@]}" -cp "$sdk" -d "$tmp/headers" "$src"/platform/headers/*.java \
    "$src/platform/ShellTaskOrganizer.java"
"${javac[@]}" -cp "$tmp/headers:$sdk" -d "$tmp/owner" "${files[@]}"
mkdir "$tmp/output"
"$JAVA_HOME/bin/java" -cp "$d8" com.android.tools.r8.D8 --min-api 37 \
    --map-diagnostics warning error --lib "$sdk" --classpath "$tmp/headers" \
    --output "$tmp/output" "$tmp"/owner/org/senemos/session/*.class
[[ -s $tmp/output/classes.dex ]]
echo "PASS hosted Shell source group with compile-only platform headers"
sha256sum < "$tmp/output/classes.dex"
"${javac[@]}" -cp "$sdk" -d "$tmp/system" "$src/server/headers/SystemService.java" \
    "$src"/platform/headers/{Flags,UnixSocketAddress,UserHandle}.java
"${javac[@]}" -cp "$tmp/system:$sdk" -d "$tmp/server" server/*.java platform/{WindowWire,WindowLock}.java
mkdir "$tmp/server-dex"
"$JAVA_HOME/bin/java" -cp "$d8" com.android.tools.r8.D8 --min-api 37 \
    --map-diagnostics warning error --lib "$sdk" --classpath "$tmp/system" --output "$tmp/server-dex" \
    "$tmp"/server/com/android/server/uke/*.class "$tmp"/server/org/senemos/session/*.class
[[ -s $tmp/server-dex/classes.dex ]]
echo "PASS hosted system server window grant"
sha256sum < "$tmp/server-dex/classes.dex"
