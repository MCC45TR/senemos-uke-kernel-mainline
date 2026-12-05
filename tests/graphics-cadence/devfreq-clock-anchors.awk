# SPDX-License-Identifier: GPL-2.0-only
# LC_ALL=C gawk -v device=DEVICE -f devfreq-clock-anchors.awk capture.trace
# Derive "start_hz end_hz" from one cadence trace before using
# devfreq-residency.awk. Record GPU_FREQ_ANCHORS 3 3 in the header. Make three
# driver reads on each side of the workload. Bracket each read with
# "uke_gpu_anchor before|after N pre" and "... N post RATE_HZ" trace markers.
# Keep devfreq events enabled until after the last bracket.
function refuse(message) {
    print "GPU clock anchors: " message > "/dev/stderr"
    failed=1
    exit 65
}
BEGIN {
    if (ARGC != 2 || device !~ /^[[:alnum:]_.,:+-]+$/)
        refuse("missing devfreq device")
}
$1=="CADENCE_CHUNK" && NR==1 { name=$2; next }
$0=="GPU_FREQ_ANCHORS 3 3" {
    if (started || header) refuse("invalid anchor header")
    header=1
    next
}
match($0, /^(overrun|commit overrun|dropped events):[[:space:]]*([0-9]+)$/, loss) {
    if (started || loss[2]+0) refuse("invalid ring statistics or trace loss")
    stats[loss[1]]++
    next
}
$0=="TRACE_START" {
    if (!name || !header || started || !stats["overrun"] ||
        stats["overrun"]!=stats["commit overrun"] || stats["overrun"]!=stats["dropped events"])
        refuse("invalid trace start")
    started=1
    next
}
started && !finished && / devfreq_frequency: / {
    if (!match($0,/ dev_name=([^[:space:]]+)/,name_field) || name_field[1]!=device)
        next
    if (!match($0,/ freq=([1-9][0-9]*)[[:space:]]+prev_freq=([1-9][0-9]*)/,freq))
        refuse("invalid clock transition")
    if (state && state!=freq[2]+0)
        refuse("clock transitions are discontinuous")
    if (!initial) initial=freq[2]+0
    state=freq[1]+0
    transitions++
    next
}
started && !finished && / tracing_mark_write: uke_cadence / {
    if ($NF==name ".start" && !opened && !pending) {
        opened=1
        clock_start=state
    } else if ($NF==name ".end" && opened && !closed && !pending) {
        closed=1
        clock_end=state
    } else refuse("invalid workload marker")
    next
}
started && !finished && / tracing_mark_write: uke_gpu_anchor / {
    if (match($0,/ uke_gpu_anchor (before|after) ([1-3]) pre$/,event)) {
        phase=event[1]
        if (pending || event[2]!=completed[phase]+1 ||
            (phase=="before" && opened) || (phase=="after" && !closed))
            refuse("invalid anchor pre-marker")
        pending=event[2]
        transitions_before=transitions
        expected=state
    } else if (match($0,/ uke_gpu_anchor (before|after) ([1-3]) post ([1-9][0-9]*)$/,event)) {
        if (!pending || pending!=event[2] || phase!=event[1])
            refuse("unpaired anchor read")
        if (transitions==transitions_before) {
            clean[phase]++
            observed[++count]=event[3]+0
            predicted[count]=expected
        }
        completed[phase]++
        pending=0
    } else refuse("invalid anchor post-marker")
    next
}
$0=="TRACE_END" { if(!closed || pending || finished) refuse("invalid trace end"); finished=1 }
END {
    if (failed) exit 65
    if (!finished || completed["before"]!=3 || completed["after"]!=3 ||
        !clean["before"] || !clean["after"])
        refuse("no unambiguous clock read on each side")
    if (!initial) initial=observed[1]
    for (i=1;i<=count;i++)
        if (observed[i]!=(predicted[i] ? predicted[i] : initial))
            refuse("bracketed read disagrees with the clock trace")
    printf "%.0f %.0f\n", clock_start ? clock_start : initial, clock_end ? clock_end : initial
}
