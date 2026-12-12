#!/usr/bin/bash
# SPDX-License-Identifier: MIT
set -euo pipefail
cd "$(dirname "$0")"
check() { awk -v first=100 -v blocks=2 -v workers=2 -f ufs-queue-check.awk; }
event() {
    printf 'ufshcd_command: %s: controller: tag: %s, size: %s, LBA: %s, opcode: 0x28 (READ_10), hwq_id: %s\n' "$@"
}
valid=$(event send_req 1 4096 100 0
        event send_req 1 4096 101 1
        event complete_rsp 1 4096 101 1
        event complete_rsp 1 4096 100 0)
check <<<"$valid" | grep -Fxq 'total_bytes=8192 queues=2 errors=0'
cases=0
for fault in '1d' '1p' '4d' '3p' '2s/101/100/' '3s/4096/8192/' '3s/tag: 1/tag: 2/' \
        's/100,/99,/' 's/101,/102,/' 's/4096,/2048,/' 's/0$/8/' 's/1$/0/' 's/4096,/0,/' \
        '1s/4096,/not-a-number,/' 's/100,/101,/' 's/READ_10/WRITE_10/' 's/0x28/0x2a/'; do
    if sed "$fault" <<<"$valid" | check >/dev/null; then
        echo "accepted $fault" >&2
        exit 1
    fi
    ((++cases))
done
echo "PASS: valid interleaved queues and $cases refusals"
