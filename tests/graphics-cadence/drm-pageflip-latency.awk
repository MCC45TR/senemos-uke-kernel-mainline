# SPDX-License-Identifier: GPL-2.0-only
# LC_ALL=C gawk -v crtc=0 -f drm-pageflip-latency.awk capture.trace
# Join a successful page-flip atomic ioctl to KWin by its user_data cookie
# and then to kernel delivery by the measured CRTC and DRM sequence.
# Collect one CADENCE_CHUNK including the DPU object, KWin thread IDs,
# kwin_atomic_p (flags and cookie), kwin_atomic_r (ret), kwin_pageflip
# (cookie, seq and CRTC object), dpu_crtc_vblank_cb and DRM delivery.
# Durations are signed microseconds. Unmatched rows retain their intervals.

function refuse(message) {
    print "DRM page-flip latency: " message > "/dev/stderr"
    failed = 1
    exit 65
}

function stamp(    i) {
    for (i = 1; i <= NF; i++)
        if ($i ~ /^[0-9]+[.][0-9]+:$/) return $i + 0
    refuse("missing trace timestamp")
}

function tid(    task) {
    if (!match($1, /-([1-9][0-9]*)$/, task)) refuse("missing thread ID")
    return task[1]
}

function cookie(value) {
    sub(/^0x0*/, "", value)
    return "id:" value
}

BEGIN {
    if (ARGC != 2 || crtc !~ /^[0-9]+$/) refuse("supply one trace and its CRTC index")
}

/^CADENCE_CHUNK / {
    if (NR != 1 || NF != 7) refuse("invalid capture header")
    chunk = $2
    next
}

/^(DPU_OBJECT|KWIN_MAIN_PID|KWIN_COMMIT_PID) / {
    if (started || NF != 2 || ($1 in header) || $2 !~ /^[1-9][0-9]*$/)
        refuse("invalid CRTC object or thread metadata")
    header[$1] = $2
    next
}

match($0, /^[[:space:]]*((commit )?overrun|dropped events):[[:space:]]*([0-9]+)$/, loss) {
    if (started || loss[3] + 0) refuse("invalid ring statistics or trace loss")
    stats[loss[1]]++
    next
}

/^TRACE_START$/ {
    if (!chunk || started || !header["DPU_OBJECT"] ||
        !header["KWIN_MAIN_PID"] || !header["KWIN_COMMIT_PID"] ||
        header["KWIN_MAIN_PID"] == header["KWIN_COMMIT_PID"] ||
        !stats["overrun"] || stats["overrun"] != stats["commit overrun"] ||
        stats["overrun"] != stats["dropped events"])
        refuse("missing capture, probe metadata or ring statistics")
    started = tracing = 1
    next
}

/^TRACE_END$/ {
    if (!tracing || !closed || closed <= opened || closed < delivered[count])
        refuse("trace ended before a valid closing marker")
    tracing = 0
    finished = 1
    next
}

!tracing { next }

/tracing_mark_write: uke_cadence / {
    if ($NF == chunk ".start" && !opened) opened = stamp()
    else if ($NF == chunk ".end" && opened && !closed) closed = stamp()
    else refuse("unexpected capture marker")
    next
}

/ kwin_atomic_p: / {
    actor = tid()
    if ((actor != header["KWIN_MAIN_PID"] && actor != header["KWIN_COMMIT_PID"]) ||
        (actor in entering) ||
        !match($0, /flags=(0x[0-9a-f]+) cookie=(0x[0-9a-f]+)$/, event))
        refuse("unexpected atomic ioctl entry")
    entering[actor] = stamp()
    flags[actor] = strtonum(event[1])
    requested[actor] = cookie(event[2])
    if (and(flags[actor], 0x101) == 0x01 && requested[actor] == "id:")
        refuse("page-flip ioctl has a zero cookie")
    next
}

/ kwin_atomic_r: / {
    actor = tid()
    if ((actor != header["KWIN_MAIN_PID"] && actor != header["KWIN_COMMIT_PID"]) ||
        !match($0, / ret=(-?[0-9]+)$/, event)) refuse("unexpected atomic ioctl return")
    now = stamp()
    if (!(actor in entering)) {
        if (opened || initial_return[actor]++) refuse("unpaired atomic ioctl return")
        next
    }
    if (now < entering[actor]) refuse("out-of-order atomic ioctl")
    if (event[1] + 0 == 0 && and(flags[actor], 0x101) == 0x01) {
        id = requested[actor]
        if (id in returned) refuse("repeated accepted page-flip cookie")
        entered[id] = entering[actor]
        returned[id] = now
        accepted++
    }
    delete entering[actor]
    next
}

/ kwin_pageflip: / {
    if (tid() != header["KWIN_MAIN_PID"] ||
        !match($0, /cookie=(0x[0-9a-f]+) seq=([0-9]+) crtc=([0-9]+)$/, event))
        refuse("invalid KWin page-flip callback")
    if (event[3] != header["DPU_OBJECT"]) next
    seq = event[2] + 0
    id = cookie(event[1])
    if (seq > 4294967295 || id == "id:") refuse("invalid callback sequence or cookie")
    if (id in dispatched) ambiguous[dispatch_sequence[id]] = ambiguous[seq] = 1
    if (seq in callback_cookie) ambiguous[seq] = 1
    dispatch_sequence[id] = seq
    callback_cookie[seq] = id
    dispatched[id] = stamp()
    next
}

match($0, / dpu_crtc_vblank_cb: id=([0-9]+)$/, event) &&
    event[1] == header["DPU_OBJECT"] {
    now = stamp()
    if (now < callbacks[callback_count]) refuse("out-of-order DPU callback")
    callbacks[++callback_count] = now
    next
}

/ drm_vblank_event_delivered: / && opened && !closed {
    if (!match($0, /file=([[:xdigit:]]+), crtc=([0-9]+), seq=([0-9]+)$/, event))
        refuse("invalid DRM delivery")
    if (event[2] != crtc || event[1] ~ /^0+$/) next
    now = stamp()
    seq = event[3] + 0
    if ((owner && event[1] != owner) || seq > 4294967295 ||
        (count && now < delivered[count])) refuse("unexpected client, sequence or event order")
    owner = event[1]
    if (count && seq == sequence[count]) next
    if (count) {
        delta = (seq - sequence[count] + 4294967296) % 4294967296
        if (delta > 1000000 || now == delivered[count]) refuse("delivery sequence reset")
        steps[count + 1] = delta
    }
    delivered[++count] = now
    sequence[count] = seq
}

END {
    if (failed) exit 65
    if (!finished || count < 2 || !accepted || !callback_count) refuse("missing deliveries, DPU callbacks or successful page-flip ioctls")
    print "sequence\tdelivered_s\tsequence_steps\tinterval_us\tjoined\tentry_to_delivery_us\treturn_to_delivery_us\tdelivery_to_callback_us\tentry_since_previous_delivery_us\tentry_after_first_dpu_callback_us"
    cursor = 1
    for (i = 1; i <= count; i++) {
        seq = sequence[i]
        now = delivered[i]
        id = callback_cookie[seq]
        delta = i > 1 ? steps[i] : 0
        interval = i > 1 ? sprintf("%.0f", (now - delivered[i - 1]) * 1000000) : "-"
        for (; cursor <= callback_count && i > 1 && callbacks[cursor] <= delivered[i - 1]; cursor++) {}
        first_callback = i > 1 && cursor <= callback_count && callbacks[cursor] <= now ?
            callbacks[cursor] : 0
        printf "%u\t%.6f\t%u\t%s\t", seq, now, delta, interval
        if (ambiguous[seq] || !(id in returned) || entered[id] > now || dispatched[id] < now) {
            print "no\t-\t-\t-\t-\t-"
        } else {
            printf "yes\t%.0f\t%.0f\t%.0f\t%s\t%s\n", (now - entered[id]) * 1000000,
                (now - returned[id]) * 1000000, (dispatched[id] - now) * 1000000,
                (i > 1 ? sprintf("%.0f", (entered[id] - delivered[i - 1]) * 1000000) : "-"),
                (first_callback ? sprintf("%.0f", (entered[id] - first_callback) * 1000000) : "-")
        }
    }
}
