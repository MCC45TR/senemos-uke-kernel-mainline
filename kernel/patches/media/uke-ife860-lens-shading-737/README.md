# IFE860 fitted lens-shading source selection

This follow-up patch binds the factory profile, read-only EEPROM
grid and active Bayer geometry to the same pinned sensor. It needs
the IFE860 lens-shading projection and sensor-layout pinning
sources. The projection keeps the sensor reference until the
caller releases it.

The source linked for AArch64 on 4 December 2026. This helper
prepares data for a caller. Camera hardware programming and an
optical comparison on POCO Pad X1 are pending.
