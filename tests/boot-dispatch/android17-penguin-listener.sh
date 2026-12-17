#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Read the disposable split UFS guest console. Only the first listener
# instance counts. A retry must never complete an earlier partial sequence.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 1 ]] || { echo "Usage: $0 SIGNED_LOG" >&2;exit 2; }
# The Android seeder parks indefinitely if conditioner setup fails.
# Only the successful setup path constructs the Tokio event loop.
tr -d '\r' <"$1" | awk '
    /^vm-init: VirtIO hardware RNG selected$/ {rng++}
    /^vm-init: acquired and released the guest wakeup source$/ {if (rng!=1 || wake++) exit 1}
    /init: starting service \047prng_seeder\047/ {if (wake!=1 || start++) exit 1}
    /init: Created socket \047\/dev\/socket\/prng_seeder\047/ {if (!start || socket++) exit 1}
    /started service \047prng_seeder\047 has pid / {
        if (!socket || pid || $NF !~ /^[1-9][0-9]*$/) exit 1
        pid=$NF
    }
    / sys_epoll_create1 -> / {
        if (!socket || $NF !~ /^0x[1-9a-f][0-9a-f]*$/ || length($NF)>9) exit 1
        reactor++
    }
    /prng_seeder: (Hanging forever|launch terminated)|init: Service \047prng_seeder\047 / {exit 1}
    END {if (rng!=1 || wake!=1 || !pid || !reactor) exit 1}
'
echo 'PASS guest wakeup source acquired and released before Android init.'
echo 'PASS Android prng_seeder advanced past VirtIO RNG setup to event loop creation.'
tr -d '\r' <"$1" | awk '
    BEGIN {
        ssd="/dev/block/bootdevice/by-name/ssd"
        count=split("libminkadaptor libqcomtee librpmb libssd SSD libgpt libdrmfs libGPreqcancel libGPreqcancel_svc libops libspl libqisl", sequence)
        for(i=1;i<=count;i++) {
            path=(sequence[i]=="SSD" ? ssd : "/vendor/lib64/" sequence[i] ".so")
            want[path]=i
        }
    }
    /^vm-init: observing guest listener opens$/ {trace++}
    /init: Loaded kernel module .*\/tee\/qcomtee\/qcomtee.ko$/ {module++}
    index($0,"init: processing action (init) from (/vendor/etc/init/hw/init.target.rc:1)") {alias_init++}
    /init: starting service \047vendor[.]qseecomd\047/ {
        if (done) next
        if (running || trace!=1 || module!=1 || alias_init!=1) exit 1
        running=1
    }
    !running || done {next}
    /started service \047vendor[.]qseecomd\047 has pid / {
        if (pid || $NF !~ /^[1-9][0-9]*$/) exit 1
        pid=$NF
    }
    / sys_openat\(/ {
        if (pending || split($0,a,"\"")!=3) exit 1
        pending=1
        path=a[2]
        if (path==ssd && !index($0,"flags: O_RDWR|O_DSYNC")) exit 1
        if (path=="/sys/class/tee" && !index($0,"flags: O_RDONLY|O_DIRECTORY")) exit 1
        if (path ~ /^\/dev\/tee[0-9]+$/) exit 1
    }
    / sys_openat -> / {
        if (!pending || $NF !~ /^0x[0-9a-f]+$/) exit 1
        pending=0
        if (path in want) {
            if (want[path]!=++opened || length($NF)>10 || dropped) exit 1
        }
        if (path=="/sys/class/tee") {
            if (!dropped || length($NF)>10 || discovery++) exit 1
            directory=$NF
        }
    }
    / sys_setuid\(/ {
        if (target++ || !/ sys_setuid\(uid: 0x3e8\)$/) exit 1
    }
    / sys_setuid -> / {
        if (!target || opened!=count || pending || $NF!="0x0" || dropped++) exit 1
    }
    # Only dot and dot-dot on the guest sysfs class (two aligned
    # linux_dirent64 records of 24 bytes), followed by EOF on that fd.
    discovery && / sys_getdents64\(/ {
        if (reading || split($0,a,"fd: ")!=2) exit 1
        sub(/,.*/,"",a[2])
        fd=a[2] ~ /^0x/ ? a[2] : sprintf("0x%x",a[2])
        if (fd!=directory) exit 1
        reading=1
    }
    discovery && / sys_getdents64 -> / {
        if (!reading || ++reads>2 || $NF!=(reads==1 ? "0x30" : "0x0")) exit 1
        reading=0
    }
    /init: Service \047vendor[.]qseecomd\047 / {
        if (!pid || !index($0,"(pid " pid ") exited with status 1") ||
            !discovery || pending || reading || reads!=2 || $NF!="1") exit 1
        done=1
    }
    END {if (!done) exit 1}
'
echo 'PASS first qseecomd opened the synthetic SSD, switched to UID 1000 and found an empty TEE class. No registration.'
