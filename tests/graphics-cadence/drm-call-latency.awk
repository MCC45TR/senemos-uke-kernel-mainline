# SPDX-License-Identifier: GPL-2.0-only
# LC_ALL=C gawk -f drm-call-latency.awk overview-gaps.tsv overview.trace
# Obtain the first argument from overview-phases.awk with -v gap_bounds=1
# using the same monotonic capture supplied as the second argument.
# Pass the same -v gap_window_ms=N to both analyzers for a nondefault window.
# Record entry and return probes named prime_*_in/out and msm_*_in/out.
# Before TRACE_START, include KERNEL_PROBE_STATS <event> <hits> <misses>
# for each configured kernel probe. Function durations are inclusive wall time
# clipped to one delivery gap per opening. Nested durations can overlap.

function refuse(message) {
    print "DRM call latency: " message > "/dev/stderr"
    failed = 1
    exit 65
}

function trace_time(    field) {
    for (field = 1; field <= NF; field++)
        if ($field ~ /^[0-9]+\.[0-9]+:$/) return $field + 0
    refuse("missing timestamp")
}

function sample(name, from, to,    left, right, duration) {
    if (!opened) return
    left = from > gap_start[trial] ? from : gap_start[trial]
    right = to < gap_end[trial] ? to : gap_end[trial]
    if (left >= right) return
    duration = right - left
    counts[trial][name]++
    totals[trial][name] += duration
    if (duration > maximum[trial][name]) maximum[trial][name] = duration
}

BEGIN {
    if (ARGC != 3) refuse("expected a gap table and its trace")
    if (gap_window_ms != "" && gap_window_ms !~ /^[1-9][0-9]*$/)
        refuse("gap_window_ms requires a positive integer")
    window_s = (gap_window_ms ? gap_window_ms : 320) / 1000
}

ARGIND == 1 {
    if (FNR == 1) {
        for (i = 1; i <= NF; i++) column[$i] = i
        if (!column["arm"] || !column["trial"] || !column["gap_start_s"] || !column["gap_end_s"])
            refuse("missing gap columns")
        next
    }
    name = $(column["arm"])
    from = $(column["gap_start_s"])
    to = $(column["gap_end_s"])
    if (name !~ /^[a-z][0-9]+$/ || (arm && name != arm) ||
        $(column["trial"]) != gaps + 1 || from !~ /^[0-9]+\.[0-9]+$/ ||
        to !~ /^[0-9]+\.[0-9]+$/ || from + 0 >= to + 0 || from + 0 < gap_end[gaps])
        refuse("invalid or unordered gap row")
    arm = name
    gap_start[++gaps] = from + 0
    gap_end[gaps] = to + 0
    next
}

/^[[:space:]]*((commit )?overrun|dropped events):[[:space:]]*[1-9]/ {
    refuse("trace buffer lost events")
}
/^KWIN_MAIN_PID / {
    if (begun || pid || NF != 2 || $2 !~ /^[1-9][0-9]*$/) refuse("invalid KWin PID")
    pid = $2 + 0
    next
}
/^KERNEL_PROBE_STATS / {
    if (begun || NF != 4 || $2 !~ /^(msm|prime)_[a-z0-9_]+_(in|out)$/ ||
        $3 !~ /^[0-9]+$/ || $4 !~ /^0+$/ || ($2 in probes))
        refuse("invalid or missed kernel probe")
    probes[$2] = $3 + 0
    next
}
/^TRACE_START$/ {
    if (begun || !pid || !gaps || !("prime_fd_out" in probes) || !("msm_submit_out" in probes))
        refuse("missing trace header or required probe statistics")
    for (name in probes) {
        peer = name
        if (!sub(/_out$/, "_in", peer)) sub(/_in$/, "_out", peer)
        if (!(peer in probes)) refuse("missing statistics for " peer)
    }
    begun = tracing = 1
    next
}
/^TRACE_END$/ {
    if (!tracing || !done) refuse("trace ended before the last trial marker")
    tracing = 0
    finished = 1
    next
}
!tracing || done { next }

/tracing_mark_write: uke_overview / {
    now = trace_time()
    if ($NF == arm ".done" && trial == gaps && !opened) {
        done = 1
        next
    }
    if ($NF == arm ".open." (trial + 1) && !opened && trial < gaps) {
        opened = now
        trial++
        if (gap_start[trial] < opened || gap_end[trial] > opened + window_s + 0.000001)
            refuse("delivery gap outside the marked opening")
    } else if ($NF == arm ".close." trial && opened && now > gap_end[trial]) {
        for (name in call_start)
            if (call_start[name] < gap_end[trial]) refuse("kernel call crosses the closing marker")
        opened = 0
    } else {
        refuse("trace and gap table disagree on the trial markers")
    }
    next
}

match($0, / ((msm|prime)_[a-z0-9_]+)_(in|out): /, event) {
    if (!($1 ~ ("-" pid "$"))) next
    name = event[1]
    direction = event[3]
    probe = name "_" direction
    if (!(probe in probes) || ++observed[probe] > probes[probe])
        refuse("kernel probe records exceed statistics for " probe)
    now = trace_time()
    if (direction == "in") {
        if (name in call_start) refuse("repeated kernel call entry for " name)
        call_start[name] = now
    } else {
        if (!(name in call_start)) {
            if (!trial && !seen_return[name]++) next
            refuse("unpaired kernel call return for " name)
        }
        if (now < call_start[name]) refuse("out-of-order kernel call for " name)
        seen_return[name] = 1
        completed[name]++
        sample(name, call_start[name], now)
        delete call_start[name]
    }
}

END {
    if (failed) exit 65
    if (!finished || !completed["prime_fd"] || !completed["msm_submit"])
        refuse("missing complete trace or measured PRIME and MSM calls")
    print "arm\ttrial\tcall\tcount\twall_ms\tmax_overlap_ms"
    PROCINFO["sorted_in"] = "@ind_str_asc"
    for (i = 1; i <= gaps; i++)
        if (i in counts)
            for (name in counts[i])
                printf "%s\t%d\t%s\t%d\t%.3f\t%.3f\n", arm, i, name, counts[i][name],
                    1000 * totals[i][name], 1000 * maximum[i][name]
}
