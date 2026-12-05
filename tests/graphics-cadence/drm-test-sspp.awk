# SPDX-License-Identifier: GPL-2.0-only
# LC_ALL=C gawk -f drm-test-sspp.awk capture.trace
# Report each complete main-thread DRM TEST_ONLY call in the workload window.
# Each resource tuple contains the five captured requirement bytes, the pipe
# number and the pipe class. A failed reservation has "-" for pipe and class.
# Capture req0 through req4 from the fitted module's proven layout. The
# analyzer deliberately leaves byte semantics to that release's evidence.

function refuse(reason) {
    print "DRM source pipe test: " reason > "/dev/stderr"
    failed = 1
    exit 65
}

function signed_status(value) {
    return (value >= 2147483648 && value <= 4294967295) ? value - 4294967296 : value
}

BEGIN {
    if (ARGC != 2) refuse("supply one fitted capture")
}

/^CADENCE_CHUNK / {
    if (FNR != 1 || NF != 7) refuse("invalid capture header")
    chunk = $2
    next
}

/^KWIN_MAIN_PID / {
    if (main_pid || started || NF != 2 || $2 !~ /^[1-9][0-9]*$/)
        refuse("invalid KWin main thread ID")
    main_pid = $2
    next
}

match($0, /^[[:space:]]*((commit )?overrun|dropped events):[[:space:]]*([0-9]+)$/, loss) {
    if (started || loss[3] + 0) refuse("missing or clean ring statistics required")
    stats[loss[1]]++
    next
}

/^TRACE_START$/ {
    if (started || !chunk || !main_pid || !stats["overrun"] ||
        stats["overrun"] != stats["commit overrun"] || stats["overrun"] != stats["dropped events"])
        refuse("incomplete trace preamble")
    started = tracing = 1
    next
}

/^TRACE_END$/ {
    if (!tracing || !closed) refuse("incomplete trace end")
    finished = 1
    tracing = 0
    next
}

!tracing { next }

/tracing_mark_write: uke_cadence / {
    if ($NF == chunk ".start" && !opened)
        opened = 1
    else if ($NF == chunk ".end" && opened && !closed)
        closed = 1
    else
        refuse("unexpected workload marker")
    next
}

!opened || closed || $1 !~ ("-" main_pid "$") { next }

/ kwin_atomic_p: / {
    if (testing || pending) refuse("overlapping main-thread test ioctls")
    if (!match($0, / flags=(0x[0-9a-f]+) cookie=0x[0-9a-f]+$/, values))
        refuse("invalid atomic ioctl flags")
    testing = and(strtonum(values[1]), 0x100) != 0
    resources = ""
    check = "missing"
    next
}

!testing { next }

/ dpu_sspp_request: / {
    if (pending || !match($0, / req0=([01]) req1=([01]) req2=([01]) req3=([01]) req4=([01])$/, values))
        refuse("invalid or overlapping source pipe requests")
    pending = values[1] "," values[2] "," values[3] "," values[4] "," values[5]
    next
}

/ dpu_sspp_selected: / {
    if (!pending || !match($0, / pipe=(0x[0-9a-f]+) id=([0-9]+) type=([0-9]+) features=0x[0-9a-f]+$/, values))
        refuse("unpaired source pipe result")
    assigned = strtonum(values[1]) != 0
    if (assigned && values[2] == 0) refuse("missing assigned pipe ID")
    resources = resources (resources ? " " : "") pending ":" (assigned ? values[2] ":" values[3] : "-:-")
    pending = ""
    requests++
    next
}

/ drm_only_result: / {
    if (pending || check != "missing" || !match($0, / ret=(-?[0-9]+)$/, values))
        refuse("invalid atomic check result")
    check = signed_status(values[1] + 0)
    next
}

/ kwin_atomic_r: / {
    if (pending || check == "missing" || !match($0, / ret=(-?[0-9]+)$/, values))
        refuse("incomplete test-only ioctl")
    result = signed_status(values[1] + 0)
    tests[++count] = result "\t" check "\t" (resources ? resources : "-")
    testing = 0
    next
}

END {
    if (failed) exit 65
    if (!finished || !count || !requests) refuse("no complete source pipe observations")
    print "ioctl_result\tatomic_check_result\tordered_resource_requests"
    for (i = 1; i <= count; i++) print tests[i]
}
