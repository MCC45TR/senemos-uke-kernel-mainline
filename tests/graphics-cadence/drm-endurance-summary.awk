# SPDX-License-Identifier: GPL-2.0-only
# LC_ALL=C gawk -v crtc=0 -f drm-endurance-summary.awk chunk-*.trace
# Supply one chronological set of captures from the same boot and workload.
# Each capture begins with:
# CADENCE_CHUNK <id> <release> <slot> <boot_sha256> <condition> <workload>
# Supply all ring-buffer stats before TRACE_START, and terminate with TRACE_END.
# Mark the measured window with uke_cadence <id>.start and <id>.end.
# A short but valid cohort prints its results and exits 3. Use
# -v minimum_frames=N for short diagnostic runs. Intra-window skipped vblanks
# and gaps near both window boundaries are reported independently.
# For one capture, slice_start and slice_end optionally select an exact trace
# interval inside the workload window with an inclusive start and exclusive end.
# DRM can trace a completion after its client was closed. Such a record has
# no file owner and does not count as a client delivery.

function refuse(message) {
    print "DRM endurance: " message > "/dev/stderr"
    failed = 1
    exit 65
}

function trace_time(    field) {
    for (field = 1; field <= NF; field++)
        if ($field ~ /^[0-9]+\.[0-9]+:$/) return $field + 0
    refuse("missing timestamp")
}

function quantile(sorted, fraction, count,    at) {
    at = int(count * fraction)
    return sorted[at + (at < count * fraction)]
}

function row(label, duration, count, gaps, steady, dropped, repeats, first, tail, values, unowned,
             sorted, i, longest) {
    asort(values, sorted)
    for (i = gaps; i >= 1 && i > gaps - 10; i--)
        longest = longest (i == gaps ? "" : ",") sprintf("%.3f", sorted[i])
    return sprintf("%s\t%.3f\t%d\t%d\t%d\t%d\t%d\t%.3f\t%.3f\t%.3f\t%.3f\t%.3f\t%s\t%d",
        label, duration, count, gaps, steady, dropped, repeats, first, tail,
        quantile(sorted, 0.95, gaps), quantile(sorted, 0.99, gaps),
        quantile(sorted, 0.999, gaps), longest, unowned)
}

BEGIN {
    if (crtc !~ /^[0-9]+$/) refuse("select the measured CRTC with -v crtc=N")
    if (minimum_frames != "" && minimum_frames !~ /^[1-9][0-9]*$/)
        refuse("minimum_frames requires a positive integer")
    floor = minimum_frames ? minimum_frames : 100000
    if (slice_start != "" || slice_end != "") {
        if (slice_start !~ /^[0-9]+[.][0-9]+$/ || slice_end !~ /^[0-9]+[.][0-9]+$/ ||
            slice_end + 0 <= slice_start + 0) refuse("invalid slice bounds")
        slice = 1
    }
}

BEGINFILE {
    if (slice && blocks) refuse("slice requires one capture")
    chunk = drmf = running = started = finished = began = ended = count = gaps = steady = 0
    dropped = repeats = ownerless = first = last = last_seq = 0
    delete stats
    delete block_values
}

/^CADENCE_CHUNK / {
    if (FNR != 1 || NF != 7 || $2 !~ /^[a-z0-9][a-z0-9-]*$/ || $2 == "total" || ($2 in chunks) ||
        $3 !~ /^[[:alnum:]._-]+$/ || $4 !~ /^[ab]$/ || $5 !~ /^[0-9a-f]{64}$/ ||
        $6 !~ /^[a-z0-9-]+$/ || $7 !~ /^[a-z0-9-]+$/)
        refuse("invalid or repeated chunk header")
    chunk = $2
    identity = $3 SUBSEP $4 SUBSEP $5 SUBSEP $6 SUBSEP $7
    if (cohort && cohort != identity) refuse("mixed boot, condition or workload")
    cohort = identity
    next
}

match($0, /^[[:space:]]*((commit )?overrun|dropped events):[[:space:]]*([0-9]+)$/, losses) {
    if (losses[3] + 0) refuse("trace buffer lost events")
    if (started || !chunk) refuse("ring statistics outside the capture header")
    stats[losses[1]]++
    next
}

/^TRACE_START$/ {
    if (started || !chunk || !stats["overrun"] ||
        stats["overrun"] != stats["commit overrun"] ||
        stats["overrun"] != stats["dropped events"])
        refuse("missing capture header or ring statistics")
    started = running = 1
    next
}

/^TRACE_END$/ {
    if (!running || !ended) refuse("trace ended without a completed workload")
    running = 0
    finished = 1
    next
}
!running { next }

/tracing_mark_write: uke_cadence / {
    now = trace_time()
    if ($NF == chunk ".start" && !began) {
        if (now < previous_end) refuse("overlapping or unordered chunks")
        began = now
        if (slice && slice_start + 0 < began) refuse("slice starts before workload")
        window_start = slice ? slice_start + 0 : began
    } else if ($NF == chunk ".end" && began && !ended && now > began && now >= last) {
        ended = now
        if (slice && slice_end + 0 > ended) refuse("slice ends after workload")
        window_end = slice ? slice_end + 0 : ended
    } else {
        refuse("unexpected workload marker")
    }
    next
}

began && !ended && /drm_vblank_event_delivered: / {
    if (!match($0, /file=([[:xdigit:]]+), crtc=([0-9]+), seq=([0-9]+)/, event))
        refuse("missing DRM file, CRTC or sequence")
    if (event[2] != crtc) next
    seq = event[3] + 0
    if (seq > 4294967295) refuse("sequence exceeds uint32")
    now = trace_time()
    if (now < began || now < last) refuse("out-of-order delivery")
    if (slice && (now < window_start || now >= slice_end + 0)) next
    if (event[1] ~ /^0+$/) {
        ownerless++
        next
    }
    if (drmf && drmf != event[1]) refuse("ambiguous DRM file")
    drmf = event[1]
    if (!last) {
        first = now
    } else {
        step = seq - last_seq
        if (step < 0) step += 4294967296
        if (step > 1000000) refuse("DRM sequence reset")
        if (!step) {
            repeats++
            next
        }
        if (now == last) refuse("distinct deliveries share one timestamp")
        gap = (now - last) * 1000
        block_values[++gaps] = all_values[++all_gaps] = gap
        steady += (step == 1)
        dropped += step - 1
    }
    count++
    last = now
    last_seq = seq
}

ENDFILE {
    if (!finished || !gaps) refuse("incomplete chunk or fewer than two distinct deliveries")
    span = 1000 * (window_end - window_start)
    startup = 1000 * (first - window_start)
    tail = 1000 * (window_end - last)
    chunks[chunk] = 1
    rows[++blocks] = row(chunk, span, count, gaps, steady, dropped, repeats, startup, tail, block_values, ownerless)
    previous_end = ended
    total_span += span
    frames += count
    total_steady += steady
    total_dropped += dropped
    total_repeats += repeats
    total_ownerless += ownerless
    if (startup > max_startup) max_startup = startup
    if (tail > max_tail) max_tail = tail
}

END {
    if (failed) exit 65
    if (!blocks) refuse("no complete chunks")
    print "chunk\tduration_ms\tunique_frames\tintervals\tone_refresh\tskipped_vblanks\tduplicates\tfirst_delay_ms\tlast_to_end_ms\tp95_ms\tp99_ms\tp99_9_ms\tworst_ms_desc\townerless_notifications"
    for (i = 1; i <= blocks; i++) print rows[i]
    print row("total", total_span, frames, all_gaps, total_steady, total_dropped,
        total_repeats, max_startup, max_tail, all_values, total_ownerless)
    if (frames < floor) exit 3
}
