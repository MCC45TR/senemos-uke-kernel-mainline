#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# On the PC, edit only a private PenguinOS spec copy. Keep the RPM's
# original reproducible epoch. SettingsLib expects a C-locale weekday.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 1 && -f $1 && ! -L $1 ]] || exit 2
old='export KBUILD_BUILD_TIMESTAMP="$(date -u -d "@$SOURCE_DATE_EPOCH" '\''+%%Y-%%m-%%d %%H:%%M:%%S UTC'\'')"'
new='export KBUILD_BUILD_TIMESTAMP="$(LC_ALL=C date -u -d "@$SOURCE_DATE_EPOCH" '\''+%%a %%b %%e %%H:%%M:%%S UTC %%Y'\'')"'
[[ $(grep -c '^export KBUILD_BUILD_TIMESTAMP=' "$1") == 1 &&
   $(grep -Ec '^export SOURCE_DATE_EPOCH=[0-9]+$' "$1") == 1 ]]
if grep -Fxq "$new" "$1";then exit 0;fi
grep -Fxq "$old" "$1"
sed -i "/^export KBUILD_BUILD_TIMESTAMP=/c\\$new" "$1"
grep -Fxq "$new" "$1"
