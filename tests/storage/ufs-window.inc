# SPDX-License-Identifier: MIT
# Device-wide counters include unrelated I/O. Only fio totals describe this file.
ufs_sample() {
    local dir=/sys/bus/platform/drivers/ufshcd-qcom/1d84000.ufshc/power
    local up active suspended resumed failed reads rsectors rtime wsectors wtime weighted
    read -r resumed </sys/power/suspend_stats/success || return 1
    read -r failed </sys/power/suspend_stats/fail || return 1
    read -r up _ </proc/uptime || return 1
    read -r active <"$dir/runtime_active_time" || return 1
    read -r suspended <"$dir/runtime_suspended_time" || return 1
    read -r reads _ rsectors rtime _ _ wsectors wtime _ _ weighted _ \
        <"/sys/class/block/$disk/stat" || return 1
    printf '%s\n' "$up $active $suspended $reads $rsectors $rtime $wsectors $wtime $weighted $resumed $failed"
}

ufs_delta() {
    printf '%s\n' "$2" "$3" | awk -v phase="$1" '
        NF!=11 || $1 !~ /^[0-9]+[.][0-9][0-9]$/ || $1>1000000000 {bad=1; exit}
        {
            $1=sprintf("%.0f", $1*1000)
            for (i=1;i<=11;i++) {
                if ($i !~ /^(0|[1-9][0-9]*)$/ || $i>9007199254740991) exit (bad=1)
                if (NR==1) start[i]=$i
                else if ((d[i]=$i-start[i])<0) exit (bad=1)
            }
        }
        END {
            if (bad || NR!=2 || !d[1] || d[10] || d[11] ||
                d[2]+d[3]>d[1]+100 || d[2]+d[3]<d[1]-100 ||
                d[5]>17592186044415 || d[7]>17592186044415) exit 1
            if (phase=="load") {
                if (d[1]<60000 || d[1]>80000 || !d[4] || d[5]<65536) exit 1
            } else if (phase=="quiet") {
                if (d[1]<29990 || d[1]>35000) exit 1
            } else if (phase=="prepare") {
                if (d[7]<65536) exit 1
            } else exit 1
            printf "{\"phase\":\"%s\",\"elapsed_ms\":%.0f,\"runtime_active_ms\":%.0f,\"runtime_suspended_ms\":%.0f,",phase,d[1],d[2],d[3]
            printf "\"host_reads\":%.0f,\"host_read_bytes\":%.0f,\"host_read_ms\":%.0f,",d[4],d[5]*512,d[6]
            printf "\"host_write_bytes\":%.0f,\"host_write_ms\":%.0f,\"host_weighted_ms\":%.0f}\n",d[7]*512,d[8],d[9]
        }'
}

ufs_result() {
    jq -sce '
        def positive: type=="number" and .>0 and floor==.;
        select(length==1) | .[0].jobs | select(length==1) | .[0] |
        select(.error==0 and .write.io_bytes==0 and .trim.io_bytes==0) | .read |
        select((.runtime|positive) and .runtime>=60000 and .runtime<75000 and
               (.total_ios|positive) and .io_bytes==.total_ios*16384 and
               .io_bytes>=33554432 and (.clat_ns.percentile["99.000000"]|positive)) |
        {runtime_ms:.runtime,requests:.total_ios,read_bytes:.io_bytes,
         p99_ns:.clat_ns.percentile["99.000000"]}'
}

ufs_extended() {
    local start finish quiet readings metrics
    start=$(ufs_sample)
    readings=$(timeout -k 2 75 fio --readonly --name=uke-read-load --filename="$file" \
        --allow_file_create=0 --direct=1 --ioengine=io_uring --rw=randread --bs=16k \
        --size=4m --offset_increment=4m --numjobs=8 --iodepth=8 \
        --cpus_allowed=0-7 --cpus_allowed_policy=split --group_reporting --output-format=json \
        --time_based --runtime=60 --rate_iops=256 | ufs_result)
    finish=$(ufs_sample)
    sleep 30
    quiet=$(ufs_sample)
    metrics=$(ufs_delta load "$start" "$finish")
    jq -en --argjson m "$metrics" --argjson r "$readings" \
        '$m.host_read_bytes >= $r.read_bytes' >/dev/null
    printf '%s\n' "$readings" "$metrics"
    ufs_delta quiet "$finish" "$quiet"
}

ufs_health() {
    jq -sce '
        def count_ok: type=="number" and .>=0 and .<9007199254740992 and floor==.;
        select(length==1) | .[0].controllers | select(type=="array" and length==1) | .[0] |
        select(.driver_events.availability=="available") |
        {maintenance,errors:.driver_events.counts,critical_health_events} |
        select((.critical_health_events|count_ok) and
            (.errors|type=="object") and
            (["phy_adapter","data_link","network","transport","dme","auto_hibernate",
              "fatal","link_startup","resume","suspend","logical_unit_resets",
              "host_resets","scsi_command_aborts"] - (.errors|keys) | length==0) and
            all(.errors[]; count_ok) and
            (.maintenance.auto_hibern8_us|count_ok) and
            (.maintenance.background_operations.status_code|count_ok) and
            (.maintenance.write_booster.flush_status_code|count_ok) and
            (.maintenance.write_booster.kernel_enabled|type=="boolean") and
            (.maintenance.write_booster.device_enabled|type=="boolean"))'
}
