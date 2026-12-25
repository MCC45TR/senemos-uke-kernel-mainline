# Uke SSC SAR samples

The Uke SSC controller publishes two optional read-only attributes on the
platform device. Each is mode 0400. The controller uses the existing SSC
feature subscriptions. Reading an attribute does not start a sensor.

| Attribute | Feature | Payload words |
| --- | --- | --- |
| `ssc_sar_frame` | `sar_sensor` | 16 |
| `ssc_sar_algo_frame` | `sar_algo` | 3 |

Each successful read returns a single newline-terminated text record.
The first three decimal fields are schema version 1, sample sequence and
firmware ticks. The remaining space-separated fields are raw binary32
bit patterns, each written as eight hexadecimal digits. The first
component is also available as an integer through `ssc_feature_samples`.
Use matching sequence and ticks from the same feature and subscription
to correlate the two views. A later read can observe a newer report.

Read `ukectl sensors features --json` for availability and current state.
On an available idle sensor, an administrator may request
`ukectl sensors features sar_algo on --json`, inspect
`ukectl sensors features samples --json`, and release the request with
`ukectl sensors features sar_algo off --json`. Substitute `sar_sensor`
for the physical stream. Preserve existing subscriptions.

Without a current standard report in an active feature subscription,
the full-frame read returns ENODATA. The on-change stream may repeat
a sequence until the firmware sends another report. The raw values do
not define distance, polarity, exposure limits or an RF policy.
