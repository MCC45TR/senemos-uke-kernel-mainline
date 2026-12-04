# SPDX-License-Identifier: GPL-2.0-only
# LC_ALL=C gawk -v crtc=0 -v dpu_id=N -f drm-vblank-stages.awk capture.trace
# Use one CADENCE_CHUNK capture with drm_vblank_event,
# drm_vblank_event_delivered and dpu_crtc_vblank_cb on the measured CRTC.
# Match DRM event source and client-delivery intervals by both sequence endpoints.
# Report DPU callbacks by trace timestamp over the matched source interval.
# DRM's reported timestamp is separate from the trace timestamp.

function refuse(message) {
    print "DRM vblank stages: " message > "/dev/stderr"
    failed = 1
    exit 65
}

function stamp(    i) {
    for (i = 1; i <= NF; i++)
        if ($i ~ /^[0-9]+\.[0-9]+:$/) return $i + 0
    refuse("missing trace timestamp")
}

function between(points, count, left, right,    i, matched) {
    for (i = 1; i <= count && points[i] <= right; i++)
        if (points[i] > left) matched++
    return matched + 0
}

BEGIN {
    if (ARGC != 2 || crtc !~ /^[0-9]+$/ || dpu_id !~ /^[1-9][0-9]*$/)
        refuse("supply one capture and its DRM CRTC index and DPU CRTC object ID")
}

/^CADENCE_CHUNK / {
    if (NR != 1 || NF != 7) refuse("invalid capture header")
    chunk = $2
    next
}

match($0, /^[[:space:]]*((commit )?overrun|dropped events):[[:space:]]*([0-9]+)$/, loss) {
    if (started || loss[3] + 0) refuse("invalid ring statistics or trace loss")
    stats[loss[1]]++
    next
}

/^TRACE_START$/ {
    if (!chunk || started || !stats["overrun"] ||
        stats["overrun"] != stats["commit overrun"] ||
        stats["overrun"] != stats["dropped events"])
        refuse("missing capture header or ring statistics")
    started = tracing = 1
    next
}

/^TRACE_END$/ {
    if (!tracing || !ended || ended <= opened || ended < last)
        refuse("trace ended before a valid closing marker")
    tracing = 0
    finished = 1
    next
}

!tracing { next }

/tracing_mark_write: uke_cadence / {
    if ($NF == chunk ".start" && !opened) opened = stamp()
    else if ($NF == chunk ".end" && opened && !ended) ended = stamp()
    else refuse("unexpected capture marker")
    next
}

!opened || ended { next }

match($0, / dpu_crtc_vblank_cb: id=([0-9]+)$/, event) && event[1] == dpu_id {
    now = stamp()
    if (irq_count && now < callbacks[irq_count]) refuse("out-of-order DPU callback")
    callbacks[++irq_count] = now
    next
}

match($0, / drm_vblank_event: crtc=([0-9]+), seq=([0-9]+), time=([0-9]+), high-prec=(true|false)$/, event) && event[1] == crtc {
    seq = event[2] + 0
    if (seq > 4294967295) refuse("invalid source sequence")
    now = stamp()
    if (core_count && now < source_points[core_count]) refuse("out-of-order DRM source")
    if (seq in core) core_duplicate[seq] = 1
    core[seq] = source_points[++core_count] = now
    reported[seq] = event[3] + 0
    precise[seq] = event[4]
    next
}

/ drm_vblank_event_delivered: / {
    if (!match($0, /file=([[:xdigit:]]+), crtc=([0-9]+), seq=([0-9]+)$/, event))
        refuse("invalid DRM delivery")
    if (event[2] != crtc || event[1] ~ /^0+$/) next
    now = stamp()
    seq = event[3] + 0
    if (seq > 4294967295 || (owner && owner != event[1]) || now < last)
        refuse("invalid delivery sequence, timestamp or client file")
    owner = event[1]
    if (last && seq == previous) next
    if (last) {
        step = (seq - previous + 4294967296) % 4294967296
        if (step > 1000000 || now == last) refuse("delivery sequence reset")
        gaps[++n] = (now - last) * 1000
        first[n] = last
        finish[n] = now
        left_seq[n] = previous
        right_seq[n] = seq
        steps[n] = step
    }
    previous = seq
    last = now
}

END {
    if (failed) exit 65
    if (!finished || !n || !core_count || !irq_count)
        refuse("missing completed capture or one of the measured stages")
    count = asorti(gaps, rank, "@val_num_desc")
    print "delivery_begin_s\tdelivery_end_s\tdelivery_gap_ms\tsequence_steps\tsource_state\tdrm_trace_span_ms\tdrm_reported_span_ms\tdrm_precise_endpoints\tdrm_events\tdpu_callbacks\tdelivery_minus_trace_span_ms"
    for (i = 1; i <= count && i <= 10; i++) {
        j = rank[i]
        a = left_seq[j]
        b = right_seq[j]
        printf "%.6f\t%.6f\t%.3f\t%d\t", first[j], finish[j], gaps[j], steps[j]
        if (!(a in core) || !(b in core) || core_duplicate[a] || core_duplicate[b] ||
            core[b] <= core[a] || reported[b] <= reported[a]) {
            print "unmatched\t-\t-\t-\t-\t-\t-"
            continue
        }
        span = 1000 * (core[b] - core[a])
        delay = gaps[j] - span
        if (delay > -0.0005 && delay < 0.0005) delay = 0
        printf "matched\t%.3f\t%.3f\t%s\t%d\t%d\t%.3f\n", span,
            (reported[b] - reported[a]) / 1000000,
            precise[a] == "true" && precise[b] == "true" ? "yes" : "no",
            between(source_points, core_count, core[a], core[b]),
            between(callbacks, irq_count, core[a], core[b]), delay
    }
}
