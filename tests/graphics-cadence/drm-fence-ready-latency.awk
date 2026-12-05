# SPDX-License-Identifier: GPL-2.0-only
# LC_ALL=C gawk -v crtc=0 -f drm-fence-ready-latency.awk pageflips.tsv capture.trace
# Generate the first input with drm-pageflip-latency.awk from the same trace.
# Also capture buffer_readable_in (buffer), buffer_readable_out (ready),
# sync_poll (ctx and seqno), and dma_fence_signaled. The first three probes
# are scoped to KWIN_COMMIT_PID. Output one row per missed delivery interval.

function refuse(message) {
    print "DRM fence readiness: " message > "/dev/stderr"
    failed = 1
    exit 65
}

function micros(value,    fields) {
    if (!match(value, /^([0-9]+)[.]([0-9]{6})$/, fields))
        refuse("invalid monotonic timestamp")
    return fields[1] * 1000000 + fields[2]
}

function stamp(    i) {
    for (i = 1; i <= NF; i++)
        if ($i ~ /^[0-9]+[.][0-9]{6}:$/) return micros(substr($i, 1, length($i) - 1))
    refuse("missing trace timestamp")
}

function commit_scope() {
    if ($1 !~ ("-" commit_pid "$")) refuse("unexpected readiness probe thread")
}

function fence_key(context, seqno) {
    # The standard fence event retains only the low 32 bits.
    if (context > 4294967295 || seqno > 4294967295 || context + 0 == 0)
        return ""
    return context SUBSEP seqno
}

BEGIN {
    if (ARGC != 3 || crtc !~ /^[0-9]+$/)
        refuse("supply a page-flip table, its trace and the CRTC index")
}

ARGIND == 1 {
    if (FNR == 1) {
        if ($1 != "sequence" || $2 != "delivered_s" || $3 != "sequence_steps" ||
            $5 != "joined" || $6 != "entry_to_delivery_us" || $10 != "entry_after_first_dpu_callback_us")
            refuse("unexpected page-flip table")
        next
    }
    at = micros($2)
    if ($1 !~ /^[0-9]+$/ || $1 > 4294967295 || $3 !~ /^[0-9]+$/ ||
        (table_count && at <= previous))
        refuse("invalid page-flip time, sequence or interval")
    steps = table_count ? ($1 - table_sequence[table_count] + 4294967296) % 4294967296 : 0
    if ($3 != steps || (table_count && (!steps || steps > 1000000)))
        refuse("page-flip interval does not match its sequence step")
    table_time[++table_count] = at
    table_sequence[table_count] = $1 + 0
    if ($3 > 1) {
        seq = $1 + 0
        missed[table_count] = seq
        if ($5 == "yes" && $6 ~ /^[0-9]+$/ && $10 ~ /^-?[0-9]+$/) {
            entry[seq] = at - $6
            dpu[seq] = entry[seq] - $10
            prior[seq] = previous
            if (dpu[seq] <= previous || dpu[seq] > at)
                refuse("first DPU callback lies outside its delivery interval")
        }
    }
    previous = at
    next
}

/^CADENCE_CHUNK / {
    if (FNR != 1 || NF != 7) refuse("invalid capture header")
    chunk = $2
    next
}

match($0, /^[[:space:]]*((commit )?overrun|dropped events):[[:space:]]*([0-9]+)$/, loss) {
    if (started || loss[3] + 0) refuse("invalid ring statistics or trace loss")
    stats[loss[1]]++
    next
}

/^DPU_OBJECT / {
    if (dpu_object || started || NF != 2 || $2 !~ /^[1-9][0-9]*$/)
        refuse("invalid DPU object identity")
    dpu_object = $2
    next
}

/^KWIN_COMMIT_PID / {
    if (commit_pid || started || NF != 2 || $2 !~ /^[1-9][0-9]*$/)
        refuse("invalid commit thread identity")
    commit_pid = $2
    next
}

/^TRACE_START$/ {
    if (!chunk || !commit_pid || !dpu_object || started || !stats["overrun"] ||
        stats["overrun"] != stats["commit overrun"] ||
        stats["overrun"] != stats["dropped events"])
        refuse("missing trace metadata or ring statistics")
    started = tracing = 1
    next
}

/^TRACE_END$/ {
    if (!tracing || !closed || closed <= opened)
        refuse("trace ended before a valid closing marker")
    finished = 1
    tracing = 0
    next
}

!tracing { next }

/tracing_mark_write: uke_cadence / {
    if ($NF == chunk ".start" && !opened) opened = stamp()
    else if ($NF == chunk ".end" && opened && !closed) closed = stamp()
    else refuse("unexpected capture marker")
    next
}

match($0, / dpu_crtc_vblank_cb: id=([0-9]+)$/, event) && event[1] == dpu_object {
    now = stamp()
    if (callback_count && now < callbacks[callback_count]) refuse("out-of-order DPU callback")
    callbacks[++callback_count] = now
    next
}

match($0, / kwin_atomic_p: .*flags=(0x[0-9a-f]+) cookie=0x[0-9a-f]+$/, event) {
    if (and(strtonum(event[1]), 0x101) == 0x01) ioctl_at[stamp()] = 1
    next
}

match($0, / dma_fence_signaled: driver=([^ ]+) timeline=([^ ]+) context=([0-9]+) seqno=([0-9]+)$/, event) {
    fence = fence_key(event[3], event[4])
    if (!fence) next
    if (fence in signal_at) duplicate_signal[fence] = 1
    signal_at[fence] = stamp()
    signal_source[fence] = event[1] "/" event[2]
    next
}

/ buffer_readable_in: / {
    commit_scope()
    if (object || !match($0, / buffer=(0x[[:xdigit:]]+)$/, event))
        refuse("malformed or nested framebuffer readiness call")
    object = event[1]
    polled = ""
    ambiguous_poll = 0
    next
}

/ sync_poll: / {
    commit_scope()
    if (!match($0, / ctx=([0-9]+) seqno=([0-9]+)$/, event))
        refuse("malformed synchronization poll")
    if (!object) {
        if (opened && !closed) refuse("poll outside framebuffer readiness call")
        next
    }
    fence = fence_key(event[1], event[2])
    if (!fence || (polled && fence != polled)) ambiguous_poll = 1
    if (!polled) {
        polled = fence
        polled_at = stamp()
    }
    next
}

/ buffer_readable_out: / {
    commit_scope()
    if (!match($0, / ready=([01])$/, event)) refuse("malformed readiness return")
    if (!object) {
        if (opened && !closed) refuse("unpaired framebuffer readiness return")
        next
    }
    if (polled && !ambiguous_poll) {
        read_at[++reads] = stamp()
        read_poll_at[reads] = polled_at
        read_key[reads] = object SUBSEP polled
        read_fence[reads] = polled
        ready[reads] = event[1] + 0
    }
    object = ""
    next
}

/ drm_vblank_event_delivered: / && opened && !closed {
    if (!match($0, /file=([[:xdigit:]]+), crtc=([0-9]+), seq=([0-9]+)$/, event))
        refuse("malformed DRM delivery")
    if (event[2] != crtc || event[1] ~ /^0+$/) next
    seq = event[3] + 0
    if (trace_count && seq == table_sequence[trace_count]) next
    if (seq != table_sequence[++trace_count] || stamp() != table_time[trace_count])
        refuse("page-flip table does not describe this trace")
}

END {
    if (failed) exit 65
    if (!finished || trace_count != table_count || !reads || !length(signal_at))
        refuse("incomplete capture or missing synchronization events")
    callback_cursor = 1
    for (i = 2; i <= table_count; i++) {
        if (!(i in missed) || !(missed[i] in entry)) continue
        seq = missed[i]
        for (; callback_cursor <= callback_count && callbacks[callback_cursor] <= prior[seq]; callback_cursor++) {}
        if (callbacks[callback_cursor] != dpu[seq] || !(entry[seq] in ioctl_at))
            refuse("page-flip interval disagrees with its ioctl or DPU trace event")
    }
    print "sequence\tstatus\tfence_source\tsignal_after_first_dpu_us\tnegative_poll_before_signal_us\tpositive_poll_after_signal_us"
    cursor = 1
    for (i = 2; i <= table_count; i++) {
        if (!(i in missed)) continue
        seq = missed[i]
        status = "no-anchor"
        if ((seq in entry) && entry[seq] > prior[seq]) {
            delete negative
            delete recovered
            candidates = 0
            for (;cursor <= reads && read_at[cursor] <= prior[seq]; cursor++) {}
            for (j = cursor; j <= reads && read_at[j] <= entry[seq]; j++) {
                key = read_key[j]
                if (read_at[j] <= dpu[seq]) {
                    if (ready[j]) delete negative[key]
                    else negative[key] = j
                } else if (ready[j] && (key in negative) && !(key in recovered)) {
                    recovered[key] = j
                    if (++candidates == 1) {
                        last_false = negative[key]
                        first_true = j
                    }
                }
            }
            if (candidates == 0) {
                status = "no-matched-transition"
            } else if (candidates != 1) {
                status = "ambiguous-transition"
            } else {
                fence = read_fence[first_true]
                if (!(fence in signal_at) || duplicate_signal[fence]) {
                    status = "missing-or-duplicate-signal"
                } else if (signal_at[fence] < read_poll_at[last_false] ||
                           signal_at[fence] > read_at[first_true]) {
                    status = "signal-outside-transition"
                } else {
                    delta = signal_at[fence] - dpu[seq]
                    status = delta == 0 ? "at-dpu" : (delta < 0 ? "before-dpu" : "after-dpu")
                    printf "%u\t%s\t%s\t%.0f\t%.0f\t%.0f\n", seq, status, signal_source[fence], delta,
                        signal_at[fence] - read_poll_at[last_false], read_at[first_true] - signal_at[fence]
                    continue
                }
            }
        }
        printf "%u\t%s\t-\t-\t-\t-\n", seq, status
    }
}
