# SPDX-License-Identifier: GPL-2.0-only
# Validate the evidence shape. Collect and authenticate observations separately.
def sha: type == "string" and test("^[a-f0-9]{64}$");
def uuid: type == "string" and test("^[a-f0-9]{8}(-[a-f0-9]{4}){3}-[a-f0-9]{12}$");
def count: type == "number" and . >= 0 and floor == .;
def paths: ["healthy", "initramfs_stall", "root_mount_failure", "late_startup_stall"];
def expected: [("a", "b") as $slot | paths[] | [$slot, .]] | sort;

def ordinary_reboot:
    . as $trial
    | .normal_reboot as $normal
    | ($trial.attempt.normal_image | sha)
    and ($normal.boot_id | uuid)
    and $normal.boot_id != $trial.good.boot_id
    and $normal.boot_id != $trial.after.boot_id
    and $normal.slot == $trial.attempt.slot
    and $normal.image == $trial.attempt.normal_image
    and $normal.successful == true
    and $normal.pending == false
    and $normal.good_image == $trial.good.image
    and $normal.early_trial_watchdog_armed == false
    and $normal.watchdog_stop_acknowledged == true
    and ($normal.evidence_sha256 | sha);

def trial:
    . as $trial
    | .good.slot as $good
    | (.good.boot_id | uuid) and (.after.boot_id | uuid)
    and .good.boot_id != .after.boot_id
    and (.good.image | sha) and (.attempt.image | sha)
    and .good.image != .attempt.image
    and .good.slot != .attempt.slot
    and (.attempt.slot == "a" or .attempt.slot == "b")
    and (.elapsed_ms | count and . > 0)
    and .operator_actions == 0
    and .after.successful == true
    and .after.pending == false
    and .after.good_image == .good.image
    and (if .path == "healthy" then
        .resets == [] and .after.slot == .attempt.slot and .after.image == .attempt.image
        and ordinary_reboot
    else
        .after.slot == $good and .after.image == .good.image
        and .after.attempt_unbootable == true
        and (.retry_budget | count and . >= 1 and . <= 7)
        and (.resets | length) == .retry_budget
        and ([.resets[].retries_remaining] == [range($trial.retry_budget - 1; -1; -1)])
        and all(.resets[];
            .reason == "watchdog_expiry" and (.evidence_sha256 | sha)
            and (.boot_id | uuid) and .boot_id != $trial.good.boot_id and .boot_id != $trial.after.boot_id)
        and ([.resets[].boot_id] | unique | length) == .retry_budget
    end);

.schema == "uke-boot-trial-v1"
and .model == "POCO Pad X1"
and (.firmware_sha256 | sha)
and (.candidate_source_sha256 | sha)
and .independent_recovery_verified == true
and (.trials | type == "array")
and ([.trials[] | [.good.slot, .path]] | sort) == expected
and all(.trials[]; trial)
