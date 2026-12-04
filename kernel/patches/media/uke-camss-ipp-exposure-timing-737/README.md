# SM7675 processed camera exposure timing

The existing opt-in IPP completion trace records the current and previous
hardware start-of-frame ticks alongside the end-of-frame ticks. It reports
whether both start latches held stable while the snapshot was taken.
Consumers can compare those latches against the completed end tick when
a new frame starts before the previous frame's DMA completion.

All ticks use the receiver clock. The frame-ID diagnostic and old trace
fields retain their original meanings. This trace makes no change to V4L2
buffer timestamps or sensor settings. With the event disabled the new
register reads are skipped.

Apply after the cumulative SM7675 CAMSS per-port lifetime layer. The host
fixture uses the applied interrupt helper with mock latches to check
unarmed, stable and changing values.
