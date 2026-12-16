# SPDX-License-Identifier: MIT
# Run only on the hash-pinned Uke init files. Keep comments and remove
# an action header only if the filter removed its last command.
function flush() {
    if (header && !(removed && !commands)) print header
    printf "%s", body
    header = body = ""
    commands = removed = 0
}
$1 == "on" { flush(); header = $0; next }
$1 == "service" || $1 == "import" { flush() }
$1 ~ /^(chmod|chown|restorecon_recursive|mkdir|copy|rm)$/ &&
    /[ \t](\/mnt\/vendor)?\/persist([\/ \t]|$)/ { removed++; next }
$1 ~ /^(mount|mkdir|restorecon_recursive)$/ &&
    /[ \t]\/(dev\/logfs|mnt\/rescue)([ \t]|$)/ { removed++; next }
$1 ~ /^(chmod|chown)$/ && /[ \t]\/dev\/block\/sd[a-z][0-9]+[ \t]*$/ { removed++; next }
{
    if (NF && $1 !~ /^#/) commands++
    body = body $0 ORS
}
END { flush() }
