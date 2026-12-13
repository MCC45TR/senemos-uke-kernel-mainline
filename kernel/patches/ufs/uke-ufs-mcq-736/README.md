# Uke UFS MCQ for Linux 7.3.6

This optional series addresses the UFS write failures reported in
[MCC45TR/uke-linux#20](https://github.com/MCC45TR/uke-linux/issues/20).
It uses the UFS device's advertised depth for shared queues and lets
SCSI requeue matching MCQ TASK SET FULL and BUSY completions.
It removes the Uke-specific legacy doorbell preference while retaining
the UFS core's existing legacy support.

Apply the series after the 7.3.6-29 UFS compatibility patch. The wrapper
checks source hashes before applying the series, after applying it, and
after restoring the source tree. The default build recipe selects the
queue mode until it explicitly includes this series.

The SK hynix Pad 7 tests are linked in
[PR #59](https://github.com/MCC45TR/senemos-uke-kernel-mainline/pull/59).
Kioxia Pad X1 qualification requires the cumulative kernel and physical
testing.
