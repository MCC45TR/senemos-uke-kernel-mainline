#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# QEMU virt exercises the two architectural entries with a diskless TCG guest.
set -euo pipefail
export LC_ALL=C
umask 077
if [[ $# -lt 6 || $# -gt 7 || ! $4 =~ ^7\.3\.6-([0-9]+-unstable|310[1234]-kvm)$ || ! $5 =~ ^[12]$ ||
      ${7:-generic} != generic ]]; then
    echo 'Usage: uke-el2-qemu-runtime.sh QEMU_ROOT IMAGE SYSTEM_MAP RELEASE EL NEW_DIRECTORY [generic]' >&2
    exit 64
fi
qemu_root=$(realpath -e "$1")
image=$(realpath -e "$2")
map=$(realpath -e "$3")
release=$4
entry_el=$5
output=$(realpath -m "$6")
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
[[ -x $qemu_root/usr/bin/qemu-system-aarch64 && -f $image && -f $map &&
   $output =~ ^/[-A-Za-z0-9_./]+$ && ${#output} -lt 98 ]]
mkdir "$output"

symbol() {
    awk -v key="$1" '$3==key {value=$1; found++}
                     END {if (found != 1) exit 1; print "0x" value}' "$map"
}

case $entry_el in 1) virtualization=off ;; 2) virtualization=on ;; esac
machine="virt,gic-version=3,virtualization=$virtualization,dtb-randomness=off"
libraries="$qemu_root/usr/lib64:$qemu_root/usr/lib"
serial=none
if [[ $release == 7.3.6-310[34]-kvm ]]; then serial="file:$output/serial.log"; fi
qemu=("$qemu_root/usr/bin/qemu-system-aarch64" -L "$qemu_root/usr/share/qemu"
      -accel tcg,thread=multi -m 512M -smp 8 -cpu cortex-a72 -display none -monitor none
      -serial "$serial" -nodefaults -nic none -no-reboot -kernel "$image")
dtb=()
if [[ $release =~ ^7\.3\.6-310[13]-kvm$ && $# == 6 ]]; then
    # Add only the logger's board alias to QEMU's generated virt FDT.
    command -v fdtput >/dev/null
    command -v fdtget >/dev/null
    LD_LIBRARY_PATH="$libraries" "${qemu[@]}" -machine "$machine,dumpdtb=$output/virt.dtb" \
        > "$output/dumpdtb.log" 2>&1
    read -r -a compatible < <(LD_LIBRARY_PATH="$libraries" fdtget -t s "$output/virt.dtb" / compatible)
    LD_LIBRARY_PATH="$libraries" fdtput -t s "$output/virt.dtb" / compatible "${compatible[@]}" xiaomi,uke
    dtb=(-dtb "$output/virt.dtb")
fi
LD_LIBRARY_PATH="$libraries" "${qemu[@]}" -machine "$machine" "${dtb[@]}" \
    -gdb "unix:$output/gdb.sock,server=on,wait=off" > "$output/qemu.log" 2>&1 &
vm=$!
trap 'if kill -0 "$vm" 2>/dev/null; then kill -TERM "$vm"; fi; wait "$vm" || :' EXIT
sleep 6
kill -0 "$vm"

gdb_open() {
    printf '%s\n' 'set auto-load off' 'set confirm off' 'set architecture aarch64' "target remote $output/gdb.sock"
}

{
    gdb_open
    cat <<GDB
set \$info = *(char **) $(symbol vmcoreinfo_data)
set \$bytes = *(unsigned long *) $(symbol vmcoreinfo_size)
if \$info == 0 || \$bytes < 128 || \$bytes > 65536
    quit 65
end
dump binary memory $output/vmcoreinfo.txt \$info \$info + \$bytes
detach
GDB
} > "$output/read-layout.gdb"
timeout 15s gdb -nx --batch -x "$output/read-layout.gdb" > "$output/read-layout.log" 2>&1
grep -Fxq "OSRELEASE=$release" "$output/vmcoreinfo.txt"

layout() {
    awk -F= -v key="$1" '$1==key {value=$2; found++}
        END {if (found != 1 || value !~ /^[0-9]+$/ || value > 1024) exit 1; print value}' "$output/vmcoreinfo.txt"
}

{
    gdb_open
    # Read sizes and offsets exported by this guest for crash dump tools.
    cat <<GDB
set \$ring = *(char **) $(symbol prb)
set \$dr = \$ring + $(layout 'OFFSET(printk_ringbuffer.desc_ring)')
set \$tx = \$ring + $(layout 'OFFSET(printk_ringbuffer.text_data_ring)')
set \$desc_bits = *(unsigned int *) (\$dr + $(layout 'OFFSET(prb_desc_ring.count_bits)'))
set \$text_bits = *(unsigned int *) (\$tx + $(layout 'OFFSET(prb_data_ring.size_bits)'))
set \$desc = *(char **) (\$dr + $(layout 'OFFSET(prb_desc_ring.descs)'))
set \$info = *(char **) (\$dr + $(layout 'OFFSET(prb_desc_ring.infos)'))
set \$text = *(char **) (\$tx + $(layout 'OFFSET(prb_data_ring.data)'))
set \$head = *(unsigned long *) (\$dr + $(layout 'OFFSET(prb_desc_ring.head_id)'))
set \$id = *(unsigned long *) (\$dr + $(layout 'OFFSET(prb_desc_ring.tail_id)'))
set \$desc_stride = $(layout 'SIZE(prb_desc)')
set \$info_stride = $(layout 'SIZE(printk_info)')
set \$len_offset = $(layout 'OFFSET(printk_info.text_len)')
set \$state_offset = $(layout 'OFFSET(prb_desc.state_var)')
set \$begin_offset = $(layout 'OFFSET(prb_desc.text_blk_lpos)') + $(layout 'OFFSET(prb_data_blk_lpos.begin)')
set \$next_offset = $(layout 'OFFSET(prb_desc.text_blk_lpos)') + $(layout 'OFFSET(prb_data_blk_lpos.next)')
GDB
    cat <<'GDB'
if $desc_bits < 4 || $desc_bits > 18 || $text_bits < 12 || $text_bits > 23
    quit 65
end
set $desc_mask = (1u << $desc_bits) - 1
set $text_mask = (1u << $text_bits) - 1
set $id_mask = 0x3fffffffffffffff
set $remaining = (($head - $id) & $id_mask) + 1
if $remaining > 4096
    quit 65
end
while $remaining > 0
    set $slot = $id & $desc_mask
    set $d = $desc + $slot * $desc_stride
    set $state_var = *(unsigned long *) ($d + $state_offset)
    set $state = $state_var >> 62
    if ($state == 1 || $state == 2) && ($state_var & $id_mask) == $id
        set $start = (*(unsigned long *) ($d + $begin_offset)) & $text_mask
        set $end = (*(unsigned long *) ($d + $next_offset)) & $text_mask
        if $start != $end && ($start & 1) == 0
            if $start > $end
                set $start = 0
            end
            set $len = *(unsigned short *) ($info + $slot * $info_stride + $len_offset)
            set $offset = $start + 8
            if $len >= 8 && $len <= 4096 && $len <= $end - $offset
                set $entry = $text + $offset
                if *(unsigned long *) ($entry - 8) == $id
                    set $prefix = *(unsigned long *) $entry
                    # Little-endian prefixes for Uke entry, SCM, SMP, CPU, Linux and KVM records.
                    if $prefix == 0x455f4c455f454b55 || $prefix == 0x5f324c455f454b55 || $prefix == 0x6d63735f6d6f6371 || $prefix == 0x6f7242203a706d73 || $prefix == 0x6c6c41203a555043 || $prefix == 0x65762078756e694c || ($prefix & 0xffffffffff) == 0x5b206d766b
                        set $i = 0
                        while $i < $len
                            printf "%c", *(unsigned char *) ($entry + $i)
                            set $i = $i + 1
                        end
                        printf "\n"
                    end
                end
            end
        end
    end
    set $id = ($id + 1) & $id_mask
    set $remaining = $remaining - 1
end
detach
GDB
} > "$output/read-records.gdb"
timeout 30s gdb -nx --batch -x "$output/read-records.gdb" > "$output/read-records.log" 2>&1
rg '^(Linux version|smp: Brought up|CPU: All CPU\(s\) started|UKE_EL_ENTRY |kvm \[)|UKE_EL2_QUERY:' "$output/read-records.log" > "$output/entry.log"
awk -v release="$release" -v el="$entry_el" '
    /^Linux version / {versions++; correct_version += ($3 == release)}
    /^CPU: All CPU\(s\) started at EL/ {summaries++; correct_el += ($0 == "CPU: All CPU(s) started at EL" el)}
    $0 == "smp: Brought up 1 node, 8 CPUs" {startup++}
    END {exit !(versions == 1 && correct_version == 1 && summaries == 1 && correct_el == 1 && startup == 1)}
' "$output/entry.log"

printf 'host-only %s EL%s %s\n' "$(date -u +%FT%T.%NZ)" "$entry_el" "$output" > "$output/run-id"
if (( ${#dtb[@]} )); then
    host_run=$(sha256sum < "$output/run-id")
    bash "$here/../../tools/boot/parse-uke-el-entry.sh" "${host_run%% *}" unknown "$output/entry.log" |
        jq --argjson el "$entry_el" -e '
            select(.status == "unknown" and .reason == "online-mask-unavailable"
              and (.records | length) == 8 and all(.records[]; .entry_el == $el))
            | . + {evidence_class: "host-test", accelerator: "tcg", startup_cpus: 8}
        ' > "$output/entry.json"
else
    if rg -q '^UKE_EL_ENTRY |UKE_EL2_QUERY:' "$output/entry.log"; then exit 65; fi
fi
if [[ $release == 7.3.6-310[34]-kvm ]]; then
    sed 's/\r$//' "$output/serial.log" > "$output/initramfs-console.log"
    console="$output/initramfs-console.log"
    grep -Fx 'UKE_EL2_INITRAMFS version=1 output=console' "$console"
    grep -Fx "UKE_EL2_INITRAMFS kernel=$release" "$console"
    grep -Fx 'UKE_EL2_INITRAMFS online=0-7' "$console"
    boot_id=$(sed -n 's/^UKE_EL2_INITRAMFS boot_id=//p' "$console")
    [[ $boot_id =~ ^[a-f0-9]{8}(-[a-f0-9]{4}){3}-[a-f0-9]{12}$ ]]
    host_boot_digest=$(printf '%s\n' "$boot_id" | sha256sum)
    if (( ${#dtb[@]} )); then expected=8; else expected=0; fi
    grep -Fx "UKE_EL2_INITRAMFS trace=snapshot entry_records=$expected" "$console"
    awk '/^UKE_EL_ENTRY|^CPU: (All CPU\(s\) started|CPUs started in inconsistent modes)/' \
        "$console" > "$output/initramfs-entry.log"
    if (( expected )); then
        bash "$here/../../tools/boot/parse-uke-el-entry.sh" "${host_boot_digest%% *}" 0-7 "$output/initramfs-entry.log" |
            jq --argjson el "$entry_el" -e '
                select(.status == "complete" and .observed_online == 8
                  and (.records | length) == 8 and all(.records[]; .entry_el == $el))
                | . + {evidence_class: "host-test", physical_device_test: false, accelerator: "tcg"}
            ' > "$output/initramfs-entry.json"
    else
        if rg -q '^UKE_EL_ENTRY' "$output/initramfs-entry.log"; then exit 65; fi
    fi
    if [[ $release == 7.3.6-3104-kvm ]]; then
        grep -Fx 'UKE_EL2_INITRAMFS query_snapshot=unavailable' "$console"
        if rg -q '^mode=query-only$|^exit_requested=' "$console"; then exit 65; fi
    fi
fi
cat "$output/entry.log"
