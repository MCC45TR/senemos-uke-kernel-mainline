#!/gbos/busybox sh
# SPDX-License-Identifier: MIT
bb=/gbos/busybox
# Start at the oldest retained record. Keep the reads large enough for a
# complete /dev/kmsg record, even immediately before the capture limit.
"$bb" timeout -s KILL 180 "$bb" sh -c '
    bb=/gbos/busybox
    exec 5>/gbos/ttyGS0
    "$bb" stty raw -echo -isig <&5 || exit 1
    exec "$bb" dd bs=8192 count=4096 <&3 >&5
' </dev/null
printf '\n' >&4
