# SPDX-License-Identifier: GPL-2.0-only
# LC_ALL=C gawk -v crtc=0 -f overview-phases.awk < one-overview-trace.log
# Measure each Overview opening in one monotonic ftrace capture. Bracket the
# trace with TRACE_START/TRACE_END and record KWIN_MAIN_PID before TRACE_START.
# Trace scene_enter/leave for QuickSceneEffect::startInternal,
# screen_enter/leave for QuickSceneEffect::addScreen, compositor_enter for
# Compositor::composite, quick_enter/leave for OffscreenQuickView::update,
# sched_switch for the KWin main PID, and drm_vblank_event_delivered.
# Mark each open and close with uke_overview <arm>.<open|close>.<trial> and
# finish with uke_overview <arm>.done. The default delivery window is 320 ms.
# With -v gap_window_ms=N, measure N ms from each opening marker.
# With -v gap_bounds=1, append the timestamp bounds needed by drm-call-latency.awk.
# With -v render_breakdown=1, record call-site entry and next-instruction
# return probes named <stage>_in and <stage>_out. Trace qml_create for
# QQmlComponent::create and kwin_view for the OffscreenQuickView constructor.
# In the OpenGL update branch trace quick_context, quick_swapchain,
# quick_acquire, quick_polish, quick_begin, quick_sync, quick_render and
# quick_end. The render stage columns measure wall time within the worst gap.

function refuse(message) {
    print "Overview phases: " message > "/dev/stderr"
    failed = 1
    exit 65
}

function trace_time(    field) {
    for (field = 1; field <= NF; field++)
        if ($field ~ /^[0-9]+\.[0-9]+:$/)
            return $field + 0
    refuse("missing timestamp")
}

function overlap(from, to, starts, ends, count,    i, first, last, duration) {
    for (i = 1; i <= count && starts[i] < to; i++) {
        first = starts[i] > from ? starts[i] : from
        last = ends[i] < to ? ends[i] : to
        if (last > first) duration += last - first
    }
    return duration
}

function finish_breakdown(    i, name, milliseconds, columns) {
    if (length(call_start) || !call_count["qml_create"] ||
        !call_count["kwin_view"] || !call_count["quick_render"])
        refuse("incomplete call-site capture for trial " trial)
    for (i = 1; i <= stage_count; i++) {
        name = stages[i]
        milliseconds = 0
        if (i <= 2)
            milliseconds = 1000 * call_total[name]
        else if (name in call_count)
            milliseconds = 1000 * overlap(gap_from, gap_from + gap,
                call_from[name], call_to[name], call_count[name])
        columns = columns sprintf("\t%.3f", milliseconds)
    }
    delete call_count
    delete call_total
    delete call_from
    delete call_to
    return columns
}

function finish_open(now,    cpu, quick) {
    if (now - opened < window_s || !scene_left || screen_start ||
        !screens || !composited || !first_delivery || !gap ||
        !first_switch || first_switch >= opened || quick_start)
        refuse("incomplete opening for trial " trial)
    cpu = overlap(opened, composited, run_from, run_to, runs)
    if (running && running < composited)
        cpu += composited - (running > opened ? running : opened)
    quick = overlap(gap_from, gap_from + gap, quick_from, quick_to, updates)
    rows[trial] = sprintf("%s\t%d\t%.3f\t%.3f\t%d\t%.3f\t%.3f\t%.3f\t%.3f\t%.3f\t%d\t%.3f",
        arm, trial, 1000 * (scene_start - opened), 1000 * (scene_left - scene_start),
        screens, 1000 * screen_total, 1000 * (composited - opened), 1000 * cpu,
        1000 * (first_delivery - opened), 1000 * gap, gap_step, 1000 * quick)
    if (render_breakdown) rows[trial] = rows[trial] finish_breakdown()
    if (gap_bounds)
        rows[trial] = rows[trial] sprintf("\t%.6f\t%.6f", gap_from, gap_from + gap)
    opened = scene_start = scene_left = screen_start = screens = screen_total = composited = 0
    first_delivery = last_delivery = last_seq = gap = gap_from = gap_step = updates = 0
    delete quick_from
    delete quick_to
}

BEGIN {
    if (crtc !~ /^[0-9]+$/) refuse("select the internal CRTC with -v crtc=N")
    if (gap_window_ms != "" && gap_window_ms !~ /^[1-9][0-9]*$/)
        refuse("gap_window_ms requires a positive integer")
    window_s = (gap_window_ms ? gap_window_ms : 320) / 1000
    if (render_breakdown)
        stage_count = split("qml_create kwin_view quick_context quick_swapchain quick_acquire quick_polish quick_begin quick_sync quick_render quick_end", stages, " ")
}

/^[[:space:]]*((commit )?overrun|dropped events):[[:space:]]*[1-9]/ {
    refuse("trace buffer lost events")
}
/^KWIN_MAIN_PID / {
    if (started || pid || NF != 2 || $2 !~ /^[1-9][0-9]*$/)
        refuse("invalid or repeated KWIN_MAIN_PID")
    pid = $2 + 0
    next
}
/^TRACE_START$/ {
    if (started || !pid) refuse("expected one trace with a KWin main PID")
    started = tracing = 1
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
    if (arm && $NF == arm ".done" && !opened && trial) {
        done = 1
        next
    }
    if (!match($NF, /^([a-z][0-9]+)\.(open|close)\.([1-9][0-9]*)$/, marker) ||
        (arm && marker[1] != arm))
        refuse("invalid Overview marker")
    arm = marker[1]
    if (marker[2] == "open") {
        if (opened || marker[3] != trial + 1)
            refuse("unexpected opening marker")
        trial++
        opened = now
    } else {
        if (!opened || marker[3] != trial)
            refuse("unexpected closing marker")
        finish_open(now)
    }
    next
}

/ sched_switch: / {
    if (!match($0, / prev_pid=([0-9]+) .* next_pid=([0-9]+) /, task))
        refuse("missing sched_switch PIDs")
    if (task[1] != pid && task[2] != pid) next
    now = trace_time()
    if (!first_switch) first_switch = now
    if (task[1] == pid) {
        if (running) {
            if (now < running) refuse("out-of-order KWin schedule out")
            run_from[++runs] = running
            run_to[runs] = now
            running = 0
        } else if (now != first_switch) {
            refuse("missing KWin schedule in")
        }
    } else {
        if (running) refuse("missing KWin schedule out")
        running = now
    }
    next
}

!opened { next }

render_breakdown && match($0, / (qml_create|kwin_view|quick_(context|swapchain|acquire|polish|begin|sync|render|end))_(in|out): /, call) {
    if (!($1 ~ ("-" pid "$"))) next
    now = trace_time()
    name = call[1]
    if ((name ~ /^quick_/ && !quick_start) || (name !~ /^quick_/ && !screen_start))
        refuse("call-site probe outside its parent for " name)
    if (call[3] == "in") {
        if (name in call_start) refuse("repeated call-site entry for " name)
        call_start[name] = now
    } else {
        if (!(name in call_start) || now < call_start[name])
            refuse("unpaired call-site return for " name)
        call_from[name][++call_count[name]] = call_start[name]
        call_to[name][call_count[name]] = now
        call_total[name] += now - call_start[name]
        delete call_start[name]
    }
    next
}

/ (scene_(enter|leave)|screen_(enter|leave)|compositor_enter|quick_(enter|leave)): / {
    if (!($1 ~ ("-" pid "$"))) next
    now = trace_time()
    if (now < opened) refuse("KWin probe precedes its marker")
    if (/ scene_enter: /) {
        if (scene_start) refuse("repeated scene entry")
        scene_start = now
    } else if (/ scene_leave: /) {
        if (!scene_start || screen_start || scene_left || now < scene_start)
            refuse("unpaired scene exit")
        scene_left = now
    } else if (/ screen_enter: /) {
        if (!scene_start || scene_left || screen_start || now < scene_start)
            refuse("screen entry outside its scene")
        screen_start = now
    } else if (/ screen_leave: /) {
        if (!screen_start || now < screen_start) refuse("unpaired screen exit")
        screen_total += now - screen_start
        screens++
        screen_start = 0
    } else if (/ compositor_enter: /) {
        if (scene_left && !composited) composited = now
    } else if (/ quick_enter: /) {
        if (quick_start) refuse("repeated Quick update entry")
        quick_start = now
    } else {
        if (!quick_start) next
        if (now < quick_start) refuse("out-of-order Quick update")
        quick_from[++updates] = quick_start
        quick_to[updates] = now
        quick_start = 0
    }
    next
}

composited && / drm_vblank_event_delivered: / {
    now = trace_time()
    if (now < composited) refuse("delivery precedes composition")
    if (now - opened > window_s) next
    if (!match($0, /file=([[:xdigit:]]+), crtc=([0-9]+), seq=([0-9]+)/, event))
        refuse("missing DRM file, CRTC or sequence")
    if (event[2] != crtc) next
    seq = event[3] + 0
    if (seq > 4294967295 || (drm_file && drm_file != event[1]))
        refuse("invalid sequence or changed DRM file")
    drm_file = event[1]
    if (last_delivery) {
        step = seq - last_seq
        if (step < 0) step += 4294967296
        if (step > 4096 || now < last_delivery)
            refuse("sequence reset or out-of-order delivery")
        if (!step) next
        if (now - last_delivery > gap) {
            gap = now - last_delivery
            gap_from = last_delivery
            gap_step = step
        }
    } else {
        first_delivery = now
    }
    last_delivery = now
    last_seq = seq
}

END {
    if (failed) exit 65
    if (!finished || !trial) refuse("missing complete trace or opening trials")
    header = "arm\ttrial\tmarker_to_scene_ms\tscene_ms\tscreen_count\tscreens_ms\tmarker_to_composite_ms\tmain_cpu_to_composite_ms\tmarker_to_delivery_ms\tworst_post_delivery_gap_ms\tworst_gap_vblank_step\tworst_gap_quick_overlap_ms"
    if (render_breakdown) {
        header = header "\tqml_create_ms\tkwin_view_ms"
        for (i = 3; i <= stage_count; i++)
            header = header "\tworst_gap_" stages[i] "_ms"
    }
    if (gap_bounds) header = header "\tgap_start_s\tgap_end_s"
    print header
    for (i = 1; i <= trial; i++) print rows[i]
}
