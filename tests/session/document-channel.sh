#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail
umask 077
src=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
javac --release 17 -encoding UTF-8 -Xlint:all -Werror -d classes \
    "$src/../../boot/session/storage/DocumentLink.java" "$src/DocumentPeer.java"
c++ -std=c++20 -O2 -Wall -Wextra -Wconversion -Werror "$src/document-channel.cpp" -o check
timeout -k 1 20 ./check
