#!/bin/bash
set -euo pipefail
patchfile=$1; shift
patch --batch --forward -p1 --fuzz=0 < "$patchfile"
trap 'patch --batch --reverse -p1 --fuzz=0 < "$patchfile"' EXIT
"$@"
