# SPDX-License-Identifier: GPL-2.0-only
# LC_ALL=C gawk -v max_gap_s=N -f integrate-discharge.awk < samples.tsv
# Supply one uninterrupted workload window. Samples contain boot-time read
# bounds, signed battery power in microwatts, two KiB values and two pressure
# counters. The result integrates only between the first and last samples.
function refuse(message) {
    print "Discharge integration: " message > "/dev/stderr"
    bad = 1
    exit 65
}
BEGIN {
    if (max_gap_s !~ /^[0-9]+([.][0-9]+)?$/ || max_gap_s + 0 <= 0)
        refuse("supply the largest admitted time between samples")
}
$1 == "DISCHARGE_SAMPLE" {
    if (NF != 8 || $2 !~ /^[0-9]+[.][0-9]+$/ || $3 !~ /^[0-9]+[.][0-9]+$/ ||
        $4 !~ /^-[1-9][0-9]*$/ || $5 !~ /^[1-9][0-9]*$/ ||
        $6 !~ /^[0-9]+$/ || $7 !~ /^[0-9]+$/ || $8 !~ /^[0-9]+$/ || $3 < $2)
        refuse("invalid sample")
    midpoint = ($2 + $3) / 2
    watts = -($4 + 0) / 1000000
    if (count) {
        delta = midpoint - previous
        if (delta <= 0 || delta > max_gap_s || $2 + 0 < last_end || $7 + 0 < last_psi || $8 + 0 < last_compact)
            refuse("discontinuous sample series")
        joules += (last_watts + watts) * delta / 2
    } else {
        begin = midpoint
        first_psi = $7 + 0
        first_compact = $8 + 0
        min_free = $5 + 0
    }
    if ($3 - $2 > max_read) max_read = $3 - $2
    if ($5 + 0 < min_free) min_free = $5 + 0
    if ($6 + 0 > max_huge) max_huge = $6 + 0
    previous = midpoint
    last_end = $3 + 0
    last_watts = watts
    last_psi = $7 + 0
    last_compact = $8 + 0
    count++
}
END {
    if (bad) exit 65
    if (count < 2) refuse("fewer than two admitted samples")
    span = previous - begin
    print "samples\tspan_s\tjoules\tmean_watts\tmax_read_s\tmin_mem_available_kib\tmax_shmem_huge_kib\tmemory_some_us\tcompaction_stall_count"
    printf "%d\t%.3f\t%.6f\t%.6f\t%.3f\t%d\t%d\t%d\t%d\n", count, span, joules,
        joules/span, max_read, min_free, max_huge, last_psi-first_psi, last_compact-first_compact
}
