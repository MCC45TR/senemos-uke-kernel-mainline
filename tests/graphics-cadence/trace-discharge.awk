# SPDX-License-Identifier: GPL-2.0-only
# LC_ALL=C gawk -f trace-discharge.awk capture.trace
# Use the output with integrate-discharge.awk and use DISCHARGE_WINDOW
# as the exact slice for drm-endurance-summary.awk.
function refuse(message) {
    print "Discharge trace: " message > "/dev/stderr"
    invalid = 1
    exit 65
}

function stamp(    field) {
    for (field = 1; field <= NF; field++)
        if ($field ~ /^[0-9]+[.][0-9]+:$/) return $field + 0
    refuse("missing marker timestamp")
}

/^CADENCE_CHUNK / {
    if (NR != 1 || NF != 7 || $2 !~ /^[a-z0-9][a-z0-9-]*$/)
        refuse("expected one cadence capture")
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
    started = 1
    next
}

/^TRACE_END$/ {
    if (!ended || finished) refuse("incomplete workload window")
    finished = 1
    next
}

started && !finished && /tracing_mark_write: uke_cadence / {
    if ($NF == chunk ".start" && !began) began = stamp()
    else if ($NF == chunk ".end" && began && !ended && !sample_start && stamp() > last_end) ended = stamp()
    else refuse("unexpected workload marker or incomplete battery sample")
    next
}

started && !finished && /tracing_mark_write: uke_discharge / {
    now = stamp()
    if (!began || ended || now <= began || now <= last_end) refuse("sample outside the measured window")
    if ($(NF-2) == "uke_discharge" && $(NF-1) == "start" && $NF == count + 1 && !sample_start) {
        sample_start = now
        next
    }
    if (NF < 12 || $(NF-10) != "uke_discharge" || $(NF-9) != "end" ||
        $(NF-8) != count + 1 || $(NF-7) != "DISCHARGE_SAMPLE" ||
        !sample_start || now <= sample_start)
        refuse("unpaired or invalid battery sample")
    midpoint = (sample_start + now) / 2
    if (!count) first_midpoint = midpoint
    samples[++count] = sprintf("DISCHARGE_SAMPLE %.6f %.6f %s %s %s %s %s",
        sample_start, now, $(NF-4), $(NF-3), $(NF-2), $(NF-1), $NF)
    last_end = now
    sample_start = 0
}

END {
    if (invalid) exit 65
    if (!finished || count < 2) refuse("fewer than two complete samples or missing trace end")
    for (i=1; i<=count; i++) print samples[i]
    printf "DISCHARGE_WINDOW %.7f %.7f\n", first_midpoint, midpoint
}
