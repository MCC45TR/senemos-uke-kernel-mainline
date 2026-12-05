# SPDX-License-Identifier: GPL-2.0-only
# LC_ALL=C gawk -v crtc=0 -f drm-commit-wait-latency.awk pageflips.tsv capture.trace
# Read one report from drm-pageflip-latency.awk and the corresponding trace.
# A same-address enqueue must survive through the matching atomic submission.
# Join the submitted ioctl to display delivery through its KWin callback cookie.
# The DPU callback is a trace reference, without assumptions about panel latch.

function refuse(message) {
    print "DRM commit wait: " message > "/dev/stderr"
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

function identity(value) {
    sub(/^0x0*/, "", value)
    if (value == "") refuse("zero object or cookie")
    return "id:" value
}

function scope(pid) {
    if (pid !~ /^[1-9][0-9]*$/ || $1 !~ ("-" pid "$"))
        refuse("unexpected probe thread")
}

function commit_field(    field) {
    if (!match($0, / commit=(0x[0-9a-f]+)( |$)/, field))
        refuse("missing commit address")
    return identity(field[1])
}

BEGIN {
    if (ARGC != 3 || crtc !~ /^[0-9]+$/)
        refuse("supply a CRTC index, page-flip table and its trace")
}

ARGIND == 1 {
    if (FNR == 1) {
        if ($1 != "sequence" || $2 != "delivered_s" || $3 != "sequence_steps" ||
            $5 != "joined" || $6 != "entry_to_delivery_us" ||
            $10 != "entry_after_first_dpu_callback_us")
            refuse("unexpected page-flip table")
        next
    }
    current = micros($2)
    if ($1 !~ /^[0-9]+$/ || $1 > 4294967295 || $3 !~ /^[0-9]+$/ ||
        (table_count && (current <= previous ||
        $3 != ($1 - table_sequence[table_count] + 4294967296) % 4294967296)))
        refuse("invalid page-flip interval")
    table_sequence[++table_count] = $1 + 0
    delivered[table_count] = current
    steps[table_count] = $3
    if ($5 == "yes" && $6 ~ /^[0-9]+$/ && $10 ~ /^-?[0-9]+$/) {
        entry_at[table_count] = current - $6
        dpu_at[table_count] = entry_at[table_count] - $10
        if (dpu_at[table_count] <= previous || dpu_at[table_count] > current)
            refuse("first DPU callback lies outside its delivery interval")
    }
    previous = current
    next
}

/^CADENCE_CHUNK / {
    if (FNR != 1 || NF != 7) refuse("invalid capture header")
    chunk = $2
    next
}

/^(DPU_OBJECT|KWIN_MAIN_PID|KWIN_COMMIT_PID) / {
    if (started || NF != 2 || ($1 in header) || $2 !~ /^[1-9][0-9]*$/)
        refuse("invalid CRTC object or thread metadata")
    header[$1] = $2
    next
}

match($0, /^[[:space:]]*((commit )?overrun|dropped events):[[:space:]]*([0-9]+)$/, fields) {
    if (started || fields[3] + 0) refuse("invalid ring statistics or trace loss")
    stats[fields[1]]++
    next
}

/^TRACE_START$/ {
    if (started || !chunk || !header["DPU_OBJECT"] || !header["KWIN_MAIN_PID"] ||
        !header["KWIN_COMMIT_PID"] || header["KWIN_MAIN_PID"] == header["KWIN_COMMIT_PID"] ||
        !stats["overrun"] || stats["overrun"] != stats["commit overrun"] ||
        stats["overrun"] != stats["dropped events"])
        refuse("incomplete capture preamble")
    started = tracing = 1
    next
}

/^TRACE_END$/ {
    if (!tracing || !closed || closed <= opened) refuse("incomplete workload window")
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

match($0, / kwin_wait_(flip|empty|target)_(in|out): /, fields) {
    scope(header["KWIN_COMMIT_PID"])
    now = stamp()
    kind = fields[1]
    if (fields[2] == "in") {
        if (active_wait) refuse("nested waits")
        active_wait = kind
        if (kind == "flip") {
            if (!match($0, / pending=(0x[0-9a-f]+)$/, pending))
                refuse("invalid pending page-flip object")
            pending_object[wait_count + 1] = identity(pending[1])
        }
        wait_begin[++wait_count] = now
        wait_kind[wait_count] = kind
        if (kind == "target") {
            if (!match($0, / wake_ns=([0-9]+) now_ns=([0-9]+)$/, times) || times[1] <= times[2])
                refuse("invalid scheduling target")
            wake_at[wait_count] = int(times[1] / 1000)
        }
    } else if (active_wait == kind && now >= wait_begin[wait_count]) {
        wait_end[wait_count] = now
        active_wait = ""
    } else if (opened || active_wait) {
        refuse("unpaired wait exit")
    }
    next
}

/ kwin_commit_enqueue: / {
    scope(header["KWIN_MAIN_PID"])
    id = commit_field()
    if (id in enqueued_at) refuse("duplicate live enqueue")
    enqueued_at[id] = stamp()
    next
}

/ kwin_commit_destroy: / {
    if ($1 !~ ("-" header["KWIN_MAIN_PID"] "$")) scope(header["KWIN_COMMIT_PID"])
    id = commit_field()
    if (id in active_cookie) {
        retired_at[active_cookie[id]] = stamp()
        delete active_cookie[id]
    }
    delete enqueued_at[id]
    delete first_head[id]
    next
}

/ kwin_head_check: / {
    scope(header["KWIN_COMMIT_PID"])
    if (head_in_progress) refuse("nested head checks")
    head_in_progress = 1
    previous_head_ready = ""
    head_id = commit_field()
    if ((head_id in enqueued_at) && !(head_id in first_head))
        first_head[head_id] = stamp()
    next
}

/ kwin_head_ready: / {
    scope(header["KWIN_COMMIT_PID"])
    if (!match($0, / ready=([01])$/, fields)) refuse("invalid head readiness result")
    if (!head_in_progress && opened) refuse("unpaired head readiness result")
    head_in_progress = 0
    previous_head_ready = "state:" fields[1]
    next
}

/ kwin_fixed_retry: / {
    scope(header["KWIN_COMMIT_PID"])
    if (previous_head_ready != "state:0" && opened)
        refuse("fixed-refresh retry without a negative head check")
    previous_head_ready = ""
    retries[++retry_count] = stamp()
    next
}

/ buffer_readable_out: / {
    scope(header["KWIN_COMMIT_PID"])
    ready_returns[++return_count] = stamp()
    next
}

/ kwin_commit_do: / {
    scope(header["KWIN_COMMIT_PID"])
    submitting = commit_field()
    if (!match($0, / flags=(0x[0-9a-f]+)$/, fields)) refuse("missing submission flags")
    submission_flags = fields[1]
    next
}

/ kwin_atomic_p: / && $1 ~ ("-" header["KWIN_COMMIT_PID"] "$") {
    if (!match($0, / flags=(0x[0-9a-f]+) cookie=(0x[0-9a-f]+)$/, fields))
        refuse("invalid atomic ioctl")
    if (submitting && submission_flags == fields[1] && and(strtonum(fields[1]), 0x101) == 1) {
        id = identity(fields[2])
        if (id in submitted_at) refuse("duplicate flip cookie")
        submitted_at[id] = stamp()
        submitted_object[id] = submitting
        active_cookie[submitting] = id
        if (submitting in enqueued_at) {
            associated_enqueue[id] = enqueued_at[submitting]
            if (submitting in first_head) associated_head[id] = first_head[submitting]
            delete enqueued_at[submitting]
            delete first_head[submitting]
        }
    }
    submitting = ""
    next
}

/ kwin_pageflip: / {
    scope(header["KWIN_MAIN_PID"])
    if (!match($0, / cookie=(0x[0-9a-f]+) seq=([0-9]+) crtc=([0-9]+)$/, fields))
        refuse("invalid page-flip callback")
    if (fields[3] != header["DPU_OBJECT"]) next
    seq = fields[2] + 0
    if (seq in cookie_by_seq) ambiguous[seq] = 1
    cookie_by_seq[seq] = identity(fields[1])
    callback_at[seq] = stamp()
    next
}

match($0, / dpu_crtc_vblank_cb: id=([0-9]+)$/, fields) && fields[1] == header["DPU_OBJECT"] {
    callbacks[stamp()] = 1
}

/ drm_vblank_event_delivered: / && opened && !closed {
    if (!match($0, /file=([[:xdigit:]]+), crtc=([0-9]+), seq=([0-9]+)$/, fields))
        refuse("invalid DRM delivery")
    if (fields[2] != crtc || fields[1] ~ /^0+$/) next
    seq = fields[3] + 0
    if (trace_count && seq == table_sequence[trace_count]) next
    if (seq != table_sequence[++trace_count] || stamp() != delivered[trace_count])
        refuse("page-flip table does not describe this trace")
}

END {
    if (failed) exit 65
    if (!finished || table_count < 2 || table_count != trace_count || !wait_count || !return_count ||
        !length(callbacks) || !length(submitted_at))
        refuse("required timing data missing")
    # The trace may stop during the final wait. All measured DPU
    # callbacks precede the closing marker, so this interval
    # is usable as a right-censored observation.
    if (active_wait) wait_end[censored_wait = wait_count] = closed
    print "sequence\twait_at_first_dpu\treadiness_return_by_first_dpu\tenqueue_from_first_dpu_us\thead_check_from_first_dpu_us\twake_target_from_first_dpu_us\tlast_fixed_retry_from_first_dpu_us\tprevious_flip_matches_wait\tprevious_kwin_dispatch_from_first_dpu_us\twait_exit_from_first_dpu_us"
    w = rb = rt = 1
    for (i = 2; i <= table_count; i++) {
        if (steps[i] <= 1 || !(i in entry_at)) continue
        seq = table_sequence[i]
        t = dpu_at[i]
        if (!(t in callbacks)) refuse("page-flip table identifies an absent DPU callback")
        cookie = cookie_by_seq[seq]
        if (seq in ambiguous || ((cookie in submitted_at) && submitted_at[cookie] != entry_at[i]))
            refuse("page-flip table disagrees with atomic ioctl")
        while (w <= wait_count && (w in wait_end) && wait_end[w] < t) w++
        while (rb <= return_count && ready_returns[rb] <= delivered[i - 1]) rb++
        while (rt <= retry_count && retries[rt] < t) rt++
        waiting = "no-active-wait"
        nominal_wake = "-"
        exit_delta = "-"
        if (w <= wait_count && wait_begin[w] <= t) {
            if (wait_begin[w] == t || wait_end[w] == t) waiting = "wait-boundary"
            else waiting = wait_kind[w]
            if (w in wake_at) nominal_wake = wake_at[w] - t
            if (w != censored_wait) exit_delta = wait_end[w] - t
        }
        retried = rt > 1 && retries[rt - 1] > delivered[i - 1] ? retries[rt - 1] - t : "-"
        prior_seq = table_sequence[i - 1]
        prior_cookie = cookie_by_seq[prior_seq]
        matching_prior = waiting == "flip" && !(prior_seq in ambiguous) &&
            (prior_cookie in submitted_object) && pending_object[w] == submitted_object[prior_cookie] &&
            (!(prior_cookie in retired_at) || retired_at[prior_cookie] > t)
        prior_dispatch = prior_seq in callback_at && !(prior_seq in ambiguous) ? callback_at[prior_seq] - t : "-"
        printf "%u\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n", seq, waiting,
            (rb <= return_count && ready_returns[rb] <= t) ? "yes" : "no",
            (cookie in associated_enqueue) ? associated_enqueue[cookie] - t : "-",
            (cookie in associated_head) ? associated_head[cookie] - t : "-",
            nominal_wake, retried, matching_prior ? "yes" : "no", prior_dispatch, exit_delta
    }
}
