#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -eu
config=${1:?Pass the final ARM64 .config}
rc=0
for option in XFRM_USER XFRM_INTERFACE XFRM_MIGRATE XFRM_STATISTICS INET_ESP INET6_ESP NETFILTER_XT_TARGET_NFLOG NETFILTER_XT_MATCH_U32; do
    grep -Fxq "CONFIG_$option=y" "$config" || { echo "Missing built-in $option" >&2; rc=1; }
done
grep -Fxq 'CONFIG_NET_KEY=m' "$config" || { echo 'Missing PF_KEY module' >&2; rc=1; }
exit "$rc"
