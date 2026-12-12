#!/usr/bin/bash
# SPDX-License-Identifier: MIT
set -euo pipefail
cd "$(dirname "$0")"
source ./ufs-window.inc
a='100.00 90000 10000 200 1024 12 4096 40 75 4 0'
b='130.00 90300 39700 210 2048 19 4416 53 89 4 0'
out=$(ufs_delta quiet "$a" "$b")
jq -e '.phase=="quiet" and .elapsed_ms==30000 and .runtime_suspended_ms==29700 and
    .host_read_bytes==524288 and .host_write_bytes==163840 and
    .host_read_ms==7 and .host_write_ms==13 and .host_weighted_ms==14' <<< "$out" >/dev/null
cases=0
reject() {
    if "$@" >/dev/null 2>&1; then echo "accepted case $cases" >&2; exit 1; fi
    ((++cases))
}
for n in {1..11}; do
    reject ufs_delta quiet "$a" "$(awk -v n="$n" '{$n="x"; print}' <<< "$b")"
    reject ufs_delta quiet "$a" "$(awk -v n="$n" '{$n=-1; print}' <<< "$b")"
done
for n in {2..9}; do
    reject ufs_delta quiet "$a" "$(awk -v n="$n" '{$n=0; print}' <<< "$b")"
done
reject ufs_delta quiet "$a" "$a"
reject ufs_delta quiet "$b" "$a"
reject ufs_delta quiet "$a" "$b 8"
reject ufs_delta quiet "$a" "$b"$'\n'"$b"
reject ufs_delta quiet "$a" "$(sed 's/ 4 0$/ 5 0/' <<< "$b")"
reject ufs_delta quiet "$a" "$(sed 's/ 4 0$/ 4 1/' <<< "$b")"
reject ufs_delta quiet "$a" "$(sed 's/39700/79700/' <<< "$b")"
reject ufs_delta quiet "$a" "$(sed 's/4416/9007199254740992/' <<< "$b")"
reject ufs_delta quiet "$a" "$(sed 's/4416/1e10/' <<< "$b")"
reject ufs_delta quiet "$a" "$(sed 's/130.00/120.00/' <<< "$b")"
reject ufs_delta load "$a" "$b"
result='{"jobs":[{"error":0,"read":{"io_bytes":67108864,"runtime":60001,"total_ios":4096,"clat_ns":{"percentile":{"99.000000":2100}}},"write":{"io_bytes":0},"trim":{"io_bytes":0}}]}'
ufs_result <<<"$result" | jq -e '.p99_ns==2100 and .requests==4096' >/dev/null
for fault in '.jobs=[]' '.jobs+=.jobs' '.jobs[0].error=1' '.jobs[0].write.io_bytes=1' \
    '.jobs[0].trim.io_bytes=1' '.jobs[0].read.runtime=59000' '.jobs[0].read.runtime=99000' \
    '.jobs[0].read.io_bytes=0' '.jobs[0].read.io_bytes=16384' '.jobs[0].read.total_ios=4000' \
    '.jobs[0].read.clat_ns={}' '.jobs[0].read.clat_ns.percentile["99.000000"]="bad"'; do
    reject ufs_result <<< "$(jq "$fault" <<<"$result")"
done
reject ufs_result <<<"$result $result"
echo "PASS UFS accounting and fio, $cases refusals"
s='160.00 150000 10000 400 132096 44 69632 95 160 4 0'
ufs_delta prepare "$a" "$s" | jq -e '.host_write_bytes == 33554432' >/dev/null
ufs_delta load "$a" "$s" | jq -e '.host_read_bytes == 67108864' >/dev/null
reject ufs_delta prepare "$a" "$b"
reject ufs_delta load "$a" "$(sed 's/132096/2048/' <<< "$s")"
reject ufs_delta quiet "$a" "$s"
reject ufs_delta wrong "$a" "$b"
echo "PASS UFS load/prepare boundaries and $cases total refusals"
health_sample='{"controllers":[{"maintenance":{"auto_hibern8_us":150000,"background_operations":{"status_code":0},
    "write_booster":{"kernel_enabled":false,"device_enabled":true,"flush_status_code":3}},
    "driver_events":{"availability":"available","counts":{"phy_adapter":0,"data_link":0,"network":0,
    "transport":0,"dme":0,"auto_hibernate":0,"fatal":0,"link_startup":0,"resume":0,"suspend":0,
    "logical_unit_resets":1,"host_resets":0,"scsi_command_aborts":0}},"critical_health_events":0}]}'
ufs_health <<< "$health_sample" | jq -e '.errors.logical_unit_resets==1' >/dev/null
for mutation in 'del(.driver_events.counts.fatal)' '.driver_events.counts.dme=null' \
    '.driver_events.counts.network=-1' '.driver_events.counts.suspend=0.2' \
    'del(.maintenance.background_operations)' '.maintenance.write_booster.kernel_enabled=0' \
    '.driver_events.availability="error"' 'del(.critical_health_events)'; do
    reject ufs_health <<< "$(jq ".controllers[0] |= ($mutation)" <<< "$health_sample")"
done
reject ufs_health <<< "$health_sample $health_sample"
reject ufs_health <<< "$(jq '.controllers+=.controllers' <<< "$health_sample")"
echo "PASS UFS health, $cases total refusals"
