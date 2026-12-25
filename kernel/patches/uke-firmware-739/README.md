# Uke firmware observation interfaces

Apply change.patch at the last Uke platform overlay, before the devel tree
is exported. The battery overlays are independent. Apply them in order
after uke-battmgr-cells, first uke-battmgr-telemetry and then
uke-battmgr-telemetry-extra. Each checks its input and output and runs
the simulated transport fixture. Use check.sh and check-sleepmon.sh
with the patched kernel source directory as their sole argument.

## Sensor subscriptions

The Uke SSC platform device provides ssc_features. Each line has four
space-separated fields, a data type followed by ready, requested and
stream active as zero or one. Requested refers to this interface only.
An independent IIO user can have the stream active without that request.

A privileged writer with CAP_SYS_ADMIN can write a listed type, one
space and either 1 or 0. A final newline is optional. Only one type
changes per write. Unknown types and unavailable starts are rejected.
Requests do not survive a reboot. Stop an existing request before
rearming a consumed single-output event.

The owner-only ssc_feature_samples attribute returns one row per valid
requested sample. Columns are data type, sequence, SSC ticks and value.
Reading never starts a measurement. An absent row means no valid result.
No endpoint implies wake from suspend or a device policy change.

| Type | Result |
|---|---|
| sar, sar_sensor, sar_algo | Qualified SAR near (1) or far (0) event |
| pedometer | Step count reported by SSC |
| device_orient | Firmware orientation enum 0 through 3 |
| tilt | Detection marker 1 |
| sig_motion | Single significant motion marker 1 |
| persist_motion_detect | Single persistent motion marker 1 |
| persist_stationary_detect | Single stationary marker 1 |

## Other diagnostics

* The sleepmonglink-apps-adsp RPMsg device provides sleepmon_state and
  dsppm_summary. Only a matching v2 greeting permits the bounded summary
  request. A timed out request disables further reads until reprobe.
* With dcvs_only enabled on the optional CPUCP observer, protocol_version
  checks the live vendor protocol, perfstat_bytes checks the descriptor
  without reading the table and dcvs_window reads the C1DCVS state on
  either side of a DynPF read. The time bounds are boottime nanoseconds.
  A changed enable state rejects the observation.
* On Uke WCN6750, uke_wmi_services reports WMI service name, numerical
  bit and advertised value. Firmware support alone does not activate a
  Linux offload.
* On SM7675 Iris, uke_hfi_replies lists lifetime packet counts for each
  decoder and encoder reply family. A count does not imply a successful
  request. No payloads are exposed.
* Each FS19xx Gain Qualification Status control returns four flags in
  order. They indicate whether the binary allows the OEM upper limit,
  protection is configured, the graph is running, and the output path is
  active. They do not authorize a gain increase.
