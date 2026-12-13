# O82 kernel ambient white balance

The Uke boot Device Tree connects the fitted O82 panel to the existing SSC
front color sensor through an IIO descriptor. Panel probing can continue
while the sensor is unavailable. The kernel uses a relative raw reading and
a bounded red or blue adjustment. The standard DRM atomic gamma path
programs the display pipeline.

The initial trial uses the kernel command line option
`panel_xiaomi_o82.ambient_white_balance=1`. The first reliable reading
establishes the reference. Initial DSPP reservation can require a modeset.
The trial samples while the panel is enabled and returns to its original
gamma on stale sensor data. HDR, non-default output color spaces and
competing DRM color state take precedence.

Use the fitted, per-device D65 ICC with the stock desktop ICC selector.
The ICC describes the static factory transform. The kernel applies the
ambient adjustment after the desktop output and the ICC should have no
ambient VCGT. The per-device ICC is generated from the unit's read-only
factory data on persist. An ICC from a visual white-card adjustment remains
a user profile. The existing factory profile compiler validates the fitted
panel and color table before export.

The [MiCode display implementation](https://github.com/MiCode/vendor_opensource_display-drivers/tree/44275c404a677d9d9e5230fedd1af2ef02fc7b9a)
documents the MSM color hardware. Its native LUT transport uses a different
input grid from the persist files. The persisted tables stay with the
unit's factory ICC. This trial uses the existing SDR DRM gamma stage for
ambient correction.

The O82 ambient test application is used separately from the native trial.
Stock compositors can apply their own color effects in a shader with no DRM
property change. Keep Night Light off during native qualification.

## Factory profile interface

The fitted MIPI DSI panel exports the read-only attributes
`factory_color_profile` and `factory_icc` alongside `touch_reset_state`
under its device directory. A validated profile is reported as
`O82 Factory sRGB D65`. The binary attribute contains the full ICC data.
The name reports `unavailable` until the fitted device has an admitted
factory profile. Reading these attributes does not change the display mode.

The kernel requests the device-local factory ICC on demand using
`qcom/sm7675/uke/o82-36-02-0a-factory-srgb-d65.icc` or
`qcom/sm7675/uke/o82-42-02-0b-factory-srgb-d65.icc`. Provision the profile
from the read-only persist exporter for the attached panel. The loader
limits the size and checks the ICC display class and LUT16 tags. The
per-unit ICC is stored on the device. The desktop can select it through
its existing ICC picker. Stock KWin stores the selected ICC file path.

The 7.3.5-52 candidate derives from the signed 7.3.5-51 recipe. Its source
bundle includes the sorted union of the signed 7.3.5-49 and 7.3.5-51 module
names. The package check rejects an omitted inherited module.

The follow-up neutral fast path skips DRM state allocation when the
calculated shift is zero and the panel driver owns no previous correction.
Apply the follow-up after the O82 capsule whose ambient header matches the
signed 7.3.5-52 source. Applying a first correction, updating a held
correction, or restoring the original LUT still runs the atomic checks.
The bounded sensor sampling continues while the display is active.

The fitted panel retains the sRGB D65 ABI in `factory_color_profile` and
`factory_icc`. It also publishes Display P3 D65 in
`factory_color_profile_p3_d65` and `factory_icc_p3_d65`. Each uses its own
firmware file and has independent lazy admission, retry and cache state.
The P3 filenames follow the same fitted-panel suffix with
`-factory-p3-d65.icc`. Each full ICC remains local to the calibrated unit.

DRM's standard EDID represents the one logical native input currently
owned by the DPU color preset. The existing O82 EDID generator can describe
sRGB or P3 after the corresponding native preset has been admitted. It
does not convey the private ICC transforms. KWin can select either full
static profile through standard ICC file selection. The native EDID path
keeps its existing private-firmware and opt-in admission.

`uke-o82-builtin-p3.dtbo` is an optional boot overlay for the fitted DSI
panel. It requests `standard_P3` and lets the original KWin expose its
Built-In color source from the resulting SDR Display P3 D65 EDID. The
legacy explicit module selector keeps priority. Missing or rejected
native P3 data, an ambiguous DSI connector or EDID setup errors revert to
the baseline before any color hardware commit. A runtime DMA error still
uses the existing REGDMA shutdown and recovery gate. The overlay must be
qualified with both panel and external output ownership before becoming
a default boot input.
