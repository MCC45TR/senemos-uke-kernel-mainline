#!/usr/bin/env bash
set -euo pipefail

here=$(cd -- "$(dirname -- "$0")" && pwd -P)
parser="$here/../../tools/boot/parse-uke-el-entry.sh"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
boot=$(printf 'fixture boot' | sha256sum | cut -d ' ' -f1)

entry() {
    local cpu=$1 el=$2 phase=linux_secondary_entry
    if (( cpu == 0 )); then phase=linux_primary_entry; fi
    printf 'UKE_EL_ENTRY version=1 phase=%s cpu=%d raw_currentel=0x%x entry_el=%d raw_mpidr=0x%016x mpidr=0x%010x mapping=1\n' \
        "$phase" "$cpu" "$((4 * el))" "$el" "$((0x80000000 + (cpu << 8)))" "$((cpu << 8))"
}

assert() {
    bash "$parser" "$boot" "$1" "$2" | jq -e "$3" >/dev/null
}

for i in {0..7}; do entry "$i" 1; done > "$tmp/el1"
for i in {0..7}; do entry "$i" 2; done > "$tmp/el2"
assert 0-7 "$tmp/el1" '.status == "complete" and .entry_el2_count == 0'
assert 0-7 "$tmp/el2" '.status == "complete" and .entry_el2_count == 8 and (.records | length) == 8 and (.records[7].evidence_ref | endswith("#line=8")) and (has("physical_device_test") | not)'
{ entry 0 2; for i in {1..7}; do entry "$i" 1; done; } > "$tmp/mixed"
assert 0-7 "$tmp/mixed" '.status == "complete" and .entry_el2_count == 1'
{ cat "$tmp/el2"; printf 'CPU: All CPU(s) started at EL2\n'; } > "$tmp/matching-summary"
assert 0-7 "$tmp/matching-summary" '.status == "complete" and .boot_mode_summary == "EL2" and .entry_el2_count == 8'
{ cat "$tmp/el2"; printf 'CPU: All CPU(s) started at EL1\n'; } > "$tmp/contradictory-summary"
assert 0-7 "$tmp/contradictory-summary" '.status == "invalid" and .reason == "entry-records-conflict-with-boot-mode-summary" and .boot_mode_summary == "EL1" and .entry_el2_count == null and (.records | length) == 8'
{ cat "$tmp/mixed"; printf 'CPU: CPUs started in inconsistent modes\n'; } > "$tmp/matching-mixed"
assert 0-7 "$tmp/matching-mixed" '.status == "complete" and .boot_mode_summary == "mixed" and .entry_el2_count == 1'
{ cat "$tmp/el2"; printf 'CPU: CPUs started in inconsistent modes\n'; } > "$tmp/contradictory-mixed"
assert 0-7 "$tmp/contradictory-mixed" '.status == "invalid" and .reason == "entry-records-conflict-with-boot-mode-summary" and .boot_mode_summary == "mixed" and .entry_el2_count == null'
{ head -n 1 "$tmp/el2"; printf 'CPU: CPUs started in inconsistent modes\n'; } > "$tmp/incomplete-mixed"
assert 0-7 "$tmp/incomplete-mixed" '.status == "unknown" and .boot_mode_summary == "mixed" and (.records | length) == 1'
printf 'CPU: All CPU(s) started at EL2\n' > "$tmp/summary-only"
assert 0-7 "$tmp/summary-only" '.status == "unknown" and .boot_mode_summary == "EL2" and .reason == "no-entry-records" and .entry_el2_count == null'
{ cat "$tmp/el2"; printf 'CPU: All CPU(s) started at EL3\n'; } > "$tmp/invalid-summary"
assert 0-7 "$tmp/invalid-summary" '.status == "invalid" and .reason == "ambiguous-boot-mode-summary" and .boot_mode_summary == null'
assert 0,2-7 "$tmp/el2" '.status == "unknown" and .observed_online == 7 and .records[1].online == false and .entry_el2_count == null'
assert unknown "$tmp/el2" '.status == "unknown" and .reason == "online-mask-unavailable" and .observed_online == null and .entry_el2_count == null and (.records | length) == 8 and all(.records[]; .online == null)'
assert 7-0 "$tmp/el2" '.status == "invalid"'
head -n 7 "$tmp/el2" > "$tmp/partial"
assert 0-7 "$tmp/partial" '.status == "unknown" and .entry_el2_count == null'
touch "$tmp/empty"
assert 0-7 "$tmp/empty" '.status == "unknown" and .reason == "no-entry-records"'
cat "$tmp/el2" "$tmp/partial" > "$tmp/overflow"
assert 0-7 "$tmp/overflow" '.reason == "entry-record-limit-exceeded"'
{ head -n 7 "$tmp/el2"; tail -n 2 "$tmp/el2" | head -n 1; } > "$tmp/repeated"
assert 0-7 "$tmp/repeated" '.reason == "duplicate-entry-identity"'
sed '1s/raw_currentel=0x8/raw_currentel=0x4/' "$tmp/el2" > "$tmp/malformed"
assert 0-7 "$tmp/malformed" '.reason == "malformed-entry-record"'
sed '2s/mpidr=0x0000000100/mpidr=0x0000000000/' "$tmp/el2" > "$tmp/wrong-mpidr"
assert 0-7 "$tmp/wrong-mpidr" '.reason == "malformed-entry-record"'
sed '1s/version=1/version=2/' "$tmp/el2" > "$tmp/wrong-version"
assert 0-7 "$tmp/wrong-version" '.reason == "malformed-entry-record"'
sed '1s/linux_primary_entry/linux_secondary_entry/;2s/linux_secondary_entry/linux_primary_entry/' "$tmp/el2" > "$tmp/wrong-primary"
assert 0-7 "$tmp/wrong-primary" '.reason == "malformed-entry-record"'

mkdir "$tmp/bin"
printf 'xiaomi,uke\0qcom,sm7675\0' > "$tmp/compatible"
sed "s@/proc/device-tree/compatible@$tmp/compatible@" \
    "$here/../../tools/boot/collect-uke-el-entry.sh" > "$tmp/collect.sh"
cp "$parser" "$here/../../tools/boot/parse-uke-el-entry.jq" "$tmp/"
cat > "$tmp/bin/uname" <<'UNAME'
#!/usr/bin/env bash
test "$1" = -m
printf 'aarch64\n'
UNAME
cat > "$tmp/bin/journalctl" <<'JOURNAL'
#!/usr/bin/env bash
set -euo pipefail
test "$2" = '--boot=0123456789abcdef0123456789abcdef'
cat "$UKE_TEST_JOURNAL"
JOURNAL
chmod 0755 "$tmp/bin/"{uname,journalctl}
{
    printf 'Linux version 7.3.6-3101-kvm (fixture)\n'
    cat "$tmp/el1"
    printf 'smp: Brought up 1 node, 8 CPUs\nCPU: All CPU(s) started at EL1\n'
    entry 1 1
} > "$tmp/retained-journal"
PATH="$tmp/bin:$PATH" UKE_TEST_JOURNAL="$tmp/retained-journal" bash "$tmp/collect.sh" \
    --retained 0123456789abcdef0123456789abcdef 7.3.6-3101-kvm "$tmp/retained-output"
retained_boot=$(printf '01234567-89ab-cdef-0123-456789abcdef\n' | sha256sum | cut -d ' ' -f1)
jq -e --arg boot "$retained_boot" '.boot_sha256 == $boot and
    .evidence_source == "retained-kernel-journal" and .startup_online_count == 8 and .boot_mode_summary == "EL1" and
    .observed_online == null and .status == "unknown" and (.records | length) == 8' \
    "$tmp/retained-output/entry.json" >/dev/null
{ cat "$tmp/retained-journal"; printf 'CPU: All CPU(s) started at EL2\n'; } > "$tmp/duplicated-journal"
PATH="$tmp/bin:$PATH" UKE_TEST_JOURNAL="$tmp/duplicated-journal" bash "$tmp/collect.sh" \
    --retained 0123456789abcdef0123456789abcdef 7.3.6-3101-kvm "$tmp/duplicated-output"
jq -e '.status == "invalid" and .reason == "ambiguous-boot-mode-summary"' \
    "$tmp/duplicated-output/entry.json" >/dev/null
if PATH="$tmp/bin:$PATH" UKE_TEST_JOURNAL="$tmp/retained-journal" bash "$tmp/collect.sh" \
    --retained 0123456789abcdef0123456789abcdef 7.3.6-31-unstable "$tmp/stale-output"; then
    echo 'A retained journal with the wrong ABI was accepted' >&2
    exit 1
fi
test ! -e "$tmp/stale-output/entry.json"
printf 'Uke EL entry parser fixtures passed\n'
