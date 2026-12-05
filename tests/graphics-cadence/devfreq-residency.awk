# SPDX-License-Identifier: GPL-2.0-only
# LC_ALL=C gawk -v device=DEVICE -f devfreq-residency.awk capture.trace
# Require a loss-free cadence capture with GPU_FREQ_ENDPOINTS measured at the
# window edges and devfreq_frequency events on the same trace clock.
# Optional slice_start and slice_end use trace-clock seconds within the capture.
# They accept the discharge sample midpoints, including half microseconds.
# For a slice, count transitions in [slice_start, slice_end).
# Output chunk, elapsed us, transitions, then frequency_Hz:residency_us pairs.

function refuse(message) {
    print "Devfreq residency: " message > "/dev/stderr"
    failed = 1
    exit 65
}

function event_time(    i, pieces) {
    for (i = 1; i <= NF; i++)
        if (match($i, /^([0-9]+)\.([0-9]{6}):$/, pieces))
            return pieces[1] * 10000000 + pieces[2] * 10
    refuse("invalid trace timestamp")
}

function bound_time(seconds,    pieces) {
    if (!match(seconds, /^([0-9]+)\.([0-9]{1,7})$/, pieces))
        refuse("invalid slice bound")
    return pieces[1] * 10000000 + pieces[2] * 10 ^ (7 - length(pieces[2]))
}

function account(frequency, from, until) {
    if (sliced) {
        if (from < slice_begin) from = slice_begin
        if (until > slice_limit) until = slice_limit
        if (until <= from) return
    }
    residency[frequency] += until - from
}

function microseconds(ticks) {
    return sprintf(ticks % 10 ? "%.1f" : "%.0f", ticks / 10)
}

BEGIN {
    if (ARGC != 2 || device !~ /^[[:alnum:]_.,:+-]+$/)
        refuse("supply one trace and a device name")
    if (slice_start != "" || slice_end != "") {
        sliced = 1
        slice_begin = bound_time(slice_start)
        slice_limit = bound_time(slice_end)
        if (slice_limit <= slice_begin)
            refuse("slice end must follow its start")
    }
}

$1 == "CADENCE_CHUNK" {
    if (NR != 1 || NF != 7 || $2 !~ /^[a-z0-9][a-z0-9-]*$/)
        refuse("invalid capture header")
    chunk = $2
}

$1 == "GPU_FREQ_ENDPOINTS" {
    if (in_trace || start_freq || NF != 3 ||
        $2 !~ /^[1-9][0-9]*$/ || $3 !~ /^[1-9][0-9]*$/)
        refuse("invalid GPU frequency endpoints")
    start_freq = $2 + 0
    end_freq = $3 + 0
}

/^(overrun|commit overrun|dropped events):/ {
    if (in_trace || $NF !~ /^0+$/) refuse("lost trace events")
    loss[substr($0, 1, index($0, ":") - 1)]++
}

$0 == "TRACE_START" {
    if (in_trace || !chunk || !start_freq || !loss["overrun"] ||
        loss["overrun"] != loss["commit overrun"] ||
        loss["overrun"] != loss["dropped events"])
        refuse("incomplete capture metadata")
    in_trace = 1
    next
}

in_trace && / tracing_mark_write: uke_cadence / && $NF == chunk ".start" {
    if (opened || closed) refuse("duplicate opening marker")
    last_time = opened = event_time()
    current_freq = start_freq
    next
}

in_trace && opened && !closed && / devfreq_frequency: / {
    if (!match($0, / dev_name=([^[:space:]]+)/, name) || name[1] != device)
        next
    if (!match($0, / freq=([1-9][0-9]*)[[:space:]]+prev_freq=([1-9][0-9]*)/, freq))
        refuse("invalid frequency event")
    now = event_time()
    if (freq[2] + 0 != current_freq || now < last_time)
        refuse("discontinuous frequency trace")
    account(current_freq, last_time, now)
    if (freq[1] + 0 != current_freq &&
        (!sliced || (now >= slice_begin && now < slice_limit)))
        transitions++
    current_freq = freq[1] + 0
    last_time = now
    next
}

in_trace && / tracing_mark_write: uke_cadence / && $NF == chunk ".end" {
    if (!opened || closed) refuse("invalid closing marker")
    closed = event_time()
    if (closed <= opened || closed < last_time || current_freq != end_freq)
        refuse("invalid endpoint frequency or closing time")
    account(current_freq, last_time, closed)
}

$0 == "TRACE_END" {
    if (!in_trace || !closed || ended) refuse("invalid trace trailer")
    ended = 1
}

END {
    if (failed) exit 65
    if (!ended) refuse("trace ended before a complete window")
    if (sliced && (slice_begin < opened || slice_limit > closed))
        refuse("slice lies outside the workload window")
    duration = sliced ? slice_limit - slice_begin : closed - opened
    count = asorti(residency, ordered, "@ind_num_asc")
    printf "%s\t%s\t%d", chunk, microseconds(duration), transitions
    for (i = 1; i <= count; i++)
        printf "\t%.0f:%s", ordered[i], microseconds(residency[ordered[i]])
    printf "\n"
}
