#!/usr/bin/env bash
set -Eeuo pipefail
source=$1
out=$2
awk '
    /^static void qcom_battmgr_uke_(protection_event_worker|queue_protection_event)\(/ {copy=1}
    copy {print}
    copy && /^}/ {copy=0; copied++}
    END {if(copied!=2) exit 1}
' "$source" > "$out/event-functions.h"
gcc -Wall -Wextra -Werror -I"$out" "$(dirname "$0")/test-events.c" -o "$out/test-events"
"$out/test-events"
[[ $(grep -Fc 'cancel_work_sync(&battmgr->protection_event_work);' "$source") == 2 ]]
[[ $(grep -Fc 'qcom_battmgr_uke_queue_protection_event(battmgr);' "$source") == 2 ]]
grep -Fq 'INIT_WORK(&battmgr->protection_event_work,' "$source"
