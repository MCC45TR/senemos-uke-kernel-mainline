# SPDX-License-Identifier: MIT
# Trace only the READ_10 range owned by this trial. Never emit physical offsets.
/ufshcd_command:/ {
    q = tag = addr = size = phase = opcode = name = ""
    for (i=1; i<NF; i++) {
        if ($i == "tag:") tag = $(i+1)
        if ($i == "size:") size = $(i+1)
        if ($i == "LBA:") addr = $(i+1)
        if ($i == "opcode:") {opcode = $(i+1); name = $(i+2)}
        if ($i == "hwq_id:") q = $(i+1)
        if ($i == "send_req:" || $i == "complete_rsp:") phase = $i
    }
    if (opcode != "0x28" || name != "(READ_10)," || q !~ /^[0-7]$/ || tag !~ /^[0-9]+,$/ || addr !~ /^[0-9]+,$/ ||
        size !~ /^[0-9]+,$/ || size+0 <= 0 || size % 4096 != 0 ||
        addr+0 < first || addr+size/4096 > first+blocks || !phase) {bad++; next}
    key = q SUBSEP tag
    if (phase == "send_req:") {
        if (key in requests) bad++
        requests[key] = addr size
        for (j = 0; j < size / 4096; j++) if (seen[addr+j]++) bad++
    } else {
        if (!(key in requests) || requests[key] != addr size) bad++
        delete requests[key]
        done[q]++
        bytes+=size+0
    }
}
END {
    for (key in requests) bad++
    for (q in done) printf "queue=%d completed=%d\n",q,done[q]
    printf "total_bytes=%d queues=%d errors=%d\n",bytes,length(done),bad
    if (!bytes || bad || length(done)!=workers || length(seen)!=blocks || bytes!=blocks*4096) exit 1
}
