# SPDX-License-Identifier: GPL-2.0-only
# LC_ALL=C gawk -f drm-vblank-summary.awk < one-overview-trace.log
# Count sequence steps between deliveries from one DRM file on each CRTC.
# The first delivery and the idle tail after each marker have separate timing.

function refuse(message) {
    print "DRM cadence: " message > "/dev/stderr"
    failed = 1
    exit 65
}

function trace_time(    field) {
    for (field = 1; field <= NF; field++)
        if ($field ~ /^[0-9]+\.[0-9]+:$/)
            return $field + 0
    refuse("missing timestamp")
}

function sample(key, step, gap, repeated) {
    if (repeated) {
        duplicates[key]++
        return
    }
    durations[key][++intervals[key]] = gap
    span[key] += step
    consecutive[key] += (step == 1)
}

function rank(sorted, fraction, n,    position) {
    position = int(n * fraction)
    return sorted[position + (position < n * fraction)]
}

/^[[:space:]]*((commit )?overrun|dropped events):[[:space:]]*[1-9]/ {
    refuse("trace buffer lost events")
}
/^TRACE_START$/ {
    if (started) refuse("expected exactly one trace")
    started = tracing = 1
    next
}
/^TRACE_END$/ {
    if (!tracing) refuse("trace ended outside a capture")
    tracing = 0
    finished = 1
    next
}
!tracing { next }

/tracing_mark_write: uke_overview / {
    phase = ""
    delete last_time
    delete last_seq
    if (match($NF, /^([a-z][0-9]+)\.(open|close)\.[0-9]+$/, marker)) {
        arm = marker[1]
        phase = marker[2]
        start = trace_time()
    }
    next
}

phase != "" && /drm_vblank_event_delivered:/ {
    now = trace_time()
    if (now < start) refuse("delivery precedes its animation marker")
    if ((now - start) * 1000 > 320) next
    if (!match($0, /file=([[:xdigit:]]+), crtc=([0-9]+), seq=([0-9]+)/, event))
        refuse("missing DRM file, CRTC or sequence")

    crtc = event[2]
    seq = event[3] + 0
    if (seq > 4294967295) refuse("sequence exceeds uint32")
    if (crtc in files && files[crtc] != event[1])
        refuse("more than one DRM file delivered on a measured CRTC")
    files[crtc] = event[1]

    if (crtc in last_seq) {
        step = seq - last_seq[crtc]
        if (step < 0) step += 4294967296
        if (step > 4096 || now < last_time[crtc])
            refuse("sequence reset or out-of-order timestamp")
        gap = (now - last_time[crtc]) * 1000
        sample(arm SUBSEP crtc SUBSEP phase, step, gap, step == 0)
        sample(substr(arm, 1, 1) SUBSEP crtc SUBSEP phase, step, gap, step == 0)
        if (step == 0) next
    }
    last_seq[crtc] = seq
    last_time[crtc] = now
}

END {
    if (failed) exit 65
    if (!finished || !length(intervals)) refuse("missing complete trace or delivery intervals")
    PROCINFO["sorted_in"] = "@ind_str_asc"
    print "arm\tcrtc\tphase\tintervals\tone_refresh\tvblank_span\tskipped\tduplicates\tgap_p95_ms\tgap_p99_ms\tgap_p99_9_ms\tworst_ms_desc"
    for (key in intervals) {
        split(key, parts, SUBSEP)
        n = asort(durations[key], ordered)
        worst = ""
        for (i = n; i >= 1 && i > n - 10; i--)
            worst = worst (i == n ? "" : ",") sprintf("%.3f", ordered[i])
        printf "%s\t%s\t%s\t%d\t%d\t%d\t%d\t%d\t%.3f\t%.3f\t%.3f\t%s\n",
            parts[1], parts[2], parts[3], n, consecutive[key], span[key], span[key] - n, duplicates[key],
            rank(ordered, 0.95, n), rank(ordered, 0.99, n), rank(ordered, 0.999, n), worst
    }
}
