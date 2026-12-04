# SPDX-License-Identifier: GPL-2.0-only
function hex(value) {
    value = tolower(value)
    sub(/^0x0*/, "", value)
    return length(value) ? value : "0"
}

function below(left, right) {
    if (length(left) != length(right)) return length(left) < length(right)
    return ("x" left) < ("x" right)
}

BEGIN {
    if (fitted == "yes") {
        pid = hex(pid)
        first = hex(first)
        limit = hex(limit)
        if (pid == "0" || !below(first, limit)) bad = 1
    }
}

/^Idx:/ {
    if (tolower($0) !~ "[[:space:]]id:0*" id ";") next
    packets++
    if ($0 ~ /I_ASYNC|I_TRACE_INFO/) sync++
    if ($0 ~ /I_ATOM/) atoms++
    if (fitted != "yes") next

    if ($0 ~ /Ctxt: [^;]*,EL[123],/) bad = 1
    if (match($0, /CID=0x[[:xdigit:]]+;/)) {
        context = hex(substr($0, RSTART + 4, RLENGTH - 5))
        if (context != pid) bad = 1
        if ($0 ~ /Ctxt: [^;]*,EL0,/) matched_context++
    }
    if ($0 ~ /I_ADDR_(CTXT_)?L_64IS[01]/ && match($0, /Addr=0x[[:xdigit:]]+;/)) {
        address = hex(substr($0, RSTART + 5, RLENGTH - 6))
        if (below(address, first) || !below(address, limit)) bad = 1
        else matched_address++
    }
}

END {
    if (packets < 3 || !sync || !atoms) exit 1
    if (fitted == "yes") {
        if (bad || !matched_context || !matched_address) {
            print "Decoded trace is missing the expected process or exceeds its user address range." > "/dev/stderr"
            exit 1
        }
        print "process_context_verified=1"
        print "user_address_range_verified=1"
    }
    print "packet_count=" packets
}
