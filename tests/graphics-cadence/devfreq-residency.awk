# SPDX-License-Identifier: GPL-2.0-only
# LC_ALL=C gawk -v device=DEVICE -f devfreq-residency.awk capture.trace
# Require a loss-free cadence capture with GPU_FREQ_ENDPOINTS measured at the
# window edges and devfreq_frequency events on the same trace clock.
# Output chunk, elapsed us, transitions, then frequency_Hz:residency_us pairs.

function refuse(message) {
    print "Devfreq residency: " message > "/dev/stderr"
    failed = 1
    exit 65
}

function time_us(    i, pieces) {
    for (i = 1; i <= NF; i++)
        if (match($i, /^([0-9]+)\.([0-9]{6}):$/, pieces))
            return pieces[1] * 1000000 + pieces[2]
    refuse("invalid trace timestamp")
}

BEGIN {
    if (ARGC != 2 || device !~ /^[[:alnum:]_.,:+-]+$/)
        refuse("supply one trace and a device name")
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
    last_time = opened = time_us()
    current_freq = start_freq
    next
}

in_trace && opened && !closed && / devfreq_frequency: / {
    if (!match($0, / dev_name=([^[:space:]]+)/, name) || name[1] != device)
        next
    if (!match($0, / freq=([1-9][0-9]*)[[:space:]]+prev_freq=([1-9][0-9]*)/, freq))
        refuse("invalid frequency event")
    now = time_us()
    if (freq[2] + 0 != current_freq || now < last_time)
        refuse("discontinuous frequency trace")
    residency[current_freq] += now - last_time
    if (freq[1] + 0 != current_freq) transitions++
    current_freq = freq[1] + 0
    last_time = now
    next
}

in_trace && / tracing_mark_write: uke_cadence / && $NF == chunk ".end" {
    if (!opened || closed) refuse("invalid closing marker")
    closed = time_us()
    if (closed <= opened || closed < last_time || current_freq != end_freq)
        refuse("invalid endpoint frequency or closing time")
    residency[current_freq] += closed - last_time
}

$0 == "TRACE_END" {
    if (!in_trace || !closed || ended) refuse("invalid trace trailer")
    ended = 1
}

END {
    if (failed) exit 65
    if (!ended) refuse("trace ended before a complete window")
    count = asorti(residency, ordered, "@ind_num_asc")
    printf "%s\t%.0f\t%d", chunk, closed - opened, transitions
    for (i = 1; i <= count; i++)
        printf "\t%.0f:%.0f", ordered[i], residency[ordered[i]]
    printf "\n"
}
