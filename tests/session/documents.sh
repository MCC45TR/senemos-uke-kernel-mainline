#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
umask 077
c++ -std=c++20 -O2 -Wall -Wextra -Wconversion -Werror "$(dirname "$0")/documents.cpp" -o "$work/check"
(cd "$work" && timeout -k 1 10 ./check)
