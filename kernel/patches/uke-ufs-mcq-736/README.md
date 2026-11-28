# Uke UFS MCQ queue depth follow-up (Linux 7.3.6)

Date: 28 November 2026. Addresses [MCC45TR/uke-linux#20](https://github.com/MCC45TR/uke-linux/issues/20).

## Cause

On the Xiaomi Pad 7 with an SK hynix HN8T05DEHKX073 UFS 3.1 device, MCQ
gives every LU a queue depth of 63 (`hba->nutrs`). The device uses shared
queueing (`bLUQueueDepth = 0`) and reports `bQueueDepth = 32`. Commands
beyond 32 are answered with TASK SET FULL (response `0x01`, status `0x28`).
The SM7675 controller completes them with OCS 4
(`OCS_MISMATCH_RESP_UPIU_SIZE`), which UFS core maps to `DID_ERROR`. After
the SCSI retries, ext4 receives I/O errors and remounts root read-only.

The regression comes from upstream commit e8ea985a8314 ("scsi: ufs: core:
Rework the SCSI host queue depth calculation code"). Mainline v7.4-rc4 is
still affected.

## Patches

| Patch | Change |
|---|---|
| `01-ufs-lu-queue-depth.patch` | Limit the LU queue depth to `bQueueDepth` with shared queueing. |
| `02-ufs-task-set-full.patch` | For OCS 4 with a well-formed RESPONSE UPIU carrying TASK SET FULL or BUSY, pass the SCSI status on, so the command is requeued and the LU queue depth is lowered. |
| `03-ufs-qcom-keep-mcq.patch` | Stop selecting the 7.3.6-29 legacy doorbell preference on Uke. The quirk itself is kept. |

Patches 01 and 02 were submitted upstream to linux-scsi on 28 November
2026 as "[PATCH 0/2] scsi: ufs: core: Fix TASK SET FULL errors with MCQ
and shared queueing". Patch 03 is project-specific.

`series` applies cleanly, without fuzz, after the 7.3.6-29 storage
candidate (`uke-ufs-legacy-doorbell.patch`) on Linux 7.3.6. The patches
touch `drivers/ufs/core/ufshcd.c` and `drivers/ufs/host/ufs-qcom.c` only.
They do not change the default build recipe. Pre-image and post-image hashes
for the cumulative recipe still need to be recorded.

## Validation

Device: Xiaomi Pad 7 (uke), 8 GB / 128 GB, SK hynix HN8T05DEHKX073,
Fedora Rawhide KDE singleboot from the 27 November archive, kernel
7.3.6-2 rebuilt with patches 01 and 02 combined
([COPR build 11401498](https://copr.fedorainfracloud.org/coprs/build/11401498/),
unofficial). MCQ enabled. Patch 03 was not needed, because 7.3.6-2 predates
the legacy doorbell preference.

| Test | Stock 7.3.6-2 | Patched |
|---|---|---|
| Root small-file copy/sync/delete (about 2.4 GB, 38k files per round) | Read-only after 61 s | 5/5 rounds in 114 s, 0 OCS, 0 ext4 errors, 9 TASK SET FULL requeued |
| Scratch ext4: 4 parallel tree copies, 5 runs | — | 0 OCS, peak 32 commands in flight |
| Scratch ext4: 16 direct-I/O writers and readers, 5 runs | — | 0 OCS |
| Scratch ext4: copies plus direct reads from sdb to sdf, 5 runs | — | 0 OCS, 28 TASK SET FULL requeued, 0 failed runs |
| Scratch ext4 copy bursts | OCS 4 bursts in 2 of 14 runs | — |

Patches 01 and 02 were build-tested on v7.4-rc4 (arm64 defconfig with
`SCSI_UFSHCD` and `SCSI_UFS_QCOM`, `LLVM=1 W=1`) without new warnings in
`drivers/ufs/`.

## Remaining work

- Build and boot the cumulative 7.3.6-30 or later recipe with this series.
  That recipe has not been built with these patches.
- The multi-LU phase ran slower with the patches (2843 s) than with a
  sysfs `queue_depth=31` workaround (2013 s). The cause is unknown.
- Test other fitted UFS devices, such as Kioxia.

## Development note

The cause analysis, patches and tablet tests were prepared with the AI
assistant Claude Code (Anthropic). They were reviewed by the submitter.
