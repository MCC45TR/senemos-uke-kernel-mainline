# SPDX-License-Identifier: MIT
# Filter /proc/cmdline and /proc/bootconfig from one boot. Keep unrelated
# device options and identifiers out of the evidence and diagnostics.
BEGIN {
    n = split("slot_suffix verifiedbootstate vbmeta.device_state veritymode vbmeta.hash_alg vbmeta.size vbmeta.digest vbmeta.public_key_digest", order, " ")
    for (i = 1; i <= n; i++) allowed["androidboot." order[i]] = 1
    if (ARGC != 3) bad = 1
}
function take(k, v) {
    if (!(k in allowed)) return
    if (++seen[k] != 1 || v !~ /^[a-z0-9_]+$/ || length(v) > 64) bad = 1
    else values[k] = v
}
FILENAME == ARGV[1] {
    if (FNR != 1) bad = 1
    for (i = 1; i <= NF; i++) {
        p = index($i, "=")
        if (p) take(substr($i, 1, p - 1), substr($i, p + 1))
        else take($i, "")
    }
    next
}
{
    key = $0
    sub(/^[ \t]+/, "", key)
    sub(/[ \t=].*$/, "", key)
    if (!(key in allowed)) next
    if ($0 !~ /^[ \t]*[a-z0-9_.]+[ \t]*=[ \t]*"[a-z0-9_]+"[ \t]*$/) { bad = 1; next }
    split($0, parts, "\"")
    take(key, parts[2])
}
END {
    if (bad) exit 1
    for (i = 1; i <= n; i++) {
        k = "androidboot." order[i]
        if (k in values) print k "=" values[k]
    }
}
