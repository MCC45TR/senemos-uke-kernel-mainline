# OV13B10 flip lifecycle

Apply this layer after the OV13B10 crop layer. The existing Bayer-preserving
offset correction now uses the active sensor mode as its origin. Clearing
a flip restores that axis. Errors propagate to the V4L2 caller, and the
driver restores the saved register pair when a write fails.

The host fixture ran both flip callbacks against all seven native register
tables. It covered repeated toggles, independent axes and I/O failures
before and during the register update. POCO Pad X1 streaming and orientation
checks are pending.
