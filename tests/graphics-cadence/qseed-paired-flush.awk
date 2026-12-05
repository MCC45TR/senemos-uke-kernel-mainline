# SPDX-License-Identifier: GPL-2.0-only
# LC_ALL=C gawk -v sw=1200 -v sh=1602 -v dw=1600 -v dh=2136 \
#   -f qseed-paired-flush.awk capture.trace
# Dimensions are per mixer. Check one paired RGB QSEED3 modeset between
# uke_qseed.start and uke_qseed.end trace markers. Supply per-CPU loss
# counters followed by TRACE_START, trace events, and TRACE_END.
# The probes must log the CPU store operands and named register writes.
# This checks their ordering and values in software. Panel output is separate.

function refuse(reason) {
    print "Paired QSEED trace: " reason > "/dev/stderr"
    failed = 1
    exit 65
}

function packed_size(width, height) {
    return lshift(height, 16) + width
}

BEGIN {
    if (ARGC != 2) refuse("supply one fitted capture")
    if (sw !~ /^[1-9][0-9]*$/ || sh !~ /^[1-9][0-9]*$/ ||
        dw !~ /^[1-9][0-9]*$/ || dh !~ /^[1-9][0-9]*$/ ||
        sw > dw || sh > dh || dw > 65535 || dh > 65535)
        refuse("supply valid per-mixer source and destination dimensions")

    count = split("phase_init_y_h phase_init_y_v phase_init_uv_h phase_init_uv_v " \
                  "phase_step_y_h phase_step_y_v phase_step_uv_h phase_step_uv_v " \
                  "preload src_size_rgb src_size_uv dst_size op_mode", names)
    split("0x90 0x94 0x98 0x9c 0x10 0x14 0x18 0x1c 0x20 0x40 0x44 0x48 0x04", offsets)
    split("0 0 0 0 " int(2097152 * sw / dw) " " int(2097152 * sh / dh) " " \
          int(2097152 * sw / dw) " " int(2097152 * sh / dh) " " \
          "0x02040204 " packed_size(sw, sh) " " packed_size(sw, sh) " " \
          packed_size(dw, dh) " 0x80030001", expected)
}

match($0, /^[[:space:]]*((commit )?overrun|dropped events):[[:space:]]*([0-9]+)$/, loss) {
    if (started || loss[3] + 0) refuse("ring counters must precede the trace and show no loss")
    status[loss[1]]++
    next
}

/^TRACE_START$/ {
    if (started || !status["overrun"] || status["overrun"] != status["commit overrun"] ||
        status["overrun"] != status["dropped events"])
        refuse("missing trace start or complete ring counters")
    started = tracing = 1
    next
}

/^TRACE_END$/ {
    if (!tracing || !closed) refuse("missing workload end marker")
    finished = 1
    tracing = 0
    next
}

!tracing { next }

/tracing_mark_write: uke_qseed\.(start|end)$/ {
    if ($NF == "uke_qseed.start" && !opened)
        opened = 1
    else if ($NF == "uke_qseed.end" && opened && !closed)
        closed = 1
    else
        refuse("unexpected workload marker")
    next
}

!opened || closed { next }

/ named_write: / {
    if (!match($0, / base=(0x[0-9a-f]+) offset=(0x[0-9a-f]+) word=(0x[0-9a-f]+) name="([^"]+)"$/, field))
        refuse("malformed named write")
    base = field[1]
    offset = strtonum(field[2])
    word = strtonum(field[3])
    name = field[4]

    if (name == "CLIFFS_DS_MERGE_CTRL") {
        if (active || lanes == 2 || seen[base] || base !~ /000$/ || offset != 0xc || word != 1)
            refuse("expected paired merge on a new destination bank")
        seen[base] = 1
        active = base
        position = lpf = 0
    } else if (name == "CLIFFS_DS_DE_LPF_BLEND") {
        if (base != active || lpf || offset != 0x64 || word != 0x3ff00000)
            refuse("unexpected destination low-pass word")
        lpf = 1
    } else if (name == "CTL_DSC_FLUSH") {
        if (offset != 0x104) refuse("unexpected DSC flush register")
        dsc_flush[base] = word
    } else if (name == "CTL_FLUSH") {
        if (offset != 0x18) refuse("unexpected CTL flush register")
        if (and(word, 0xc0) && (active || lanes) && !ctl_flush) {
            if (active || lanes != 2 || and(word, 0xc0) != 0xc0)
                refuse("both destination banks must precede the shared LM0/LM1 flush")
            if (and(word, 0x400000) && !(base in dsc_flush))
                refuse("missing DSC sub-flush on the shared controller")
            ctl_flush = word
            ctl_dsc = base in dsc_flush ? sprintf("0x%x", dsc_flush[base]) : "-"
        }
        delete dsc_flush[base]
    }
    next
}

match($0, / (phase_init_[a-z_]+|phase_step_[a-z_]+|preload|src_size_rgb|src_size_uv|dst_size|op_mode): /, event) {
    if (!match($0, / rel=([0-9]+) addr=(0x[0-9a-f]+) offset=(0x[0-9a-f]+) word=(0x[0-9a-f]+)$/, field))
        refuse("malformed QSEED store")
    if (field[1] + 0) next
    if (!active || !lpf || event[1] != names[++position])
        refuse("missing, repeated or out-of-order QSEED store")

    offset = strtonum(field[3])
    address = field[2]
    bank = substr(address, 1, length(address) - 3) "000"
    low = "0x" substr(address, length(address) - 2)
    if (bank != active || strtonum(low) != offset || offset != strtonum(offsets[position]))
        refuse("store address does not match its destination bank and register")
    if (strtonum(field[4]) != strtonum(expected[position]))
        refuse("unexpected value for " event[1])
    if (position == count) {
        lanes++
        active = ""
    }
}

END {
    if (failed) exit 65
    if (!finished || lanes != 2 || active || !ctl_flush)
        refuse("incomplete paired modeset trace")
    print "destination_banks\twords_per_bank\tctl_flush\tdsc_flush"
    printf "%d\t%d\t0x%x\t%s\n", lanes, count, ctl_flush, ctl_dsc
}
