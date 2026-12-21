#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
bash "$(dirname "$0")/check-sar.sh" "$1"
bash "$(dirname "$0")/check-sleep.sh" "$1"
