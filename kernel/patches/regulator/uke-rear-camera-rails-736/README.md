# Uke rear camera rail admission (Linux 7.3.6)

Date: 2 December 2026.

## Problem

`rpmh_uke_rear_camera_rail_ready()` compared `of_node_full_name(node)` with a
full path. That function returns only the last path component
(`rpmh-regulator-ldoe6`), so `ldoe6` (rear DVDD) and `ldob14` (lens VAF) were
always rejected with `-ENODEV`, and the rear sensor waited for its supplier:

```
9-0010  i2c: wait for supplier /soc/rsc@17a00000/drv@2/rpmh-regulator-ldoe6/regulator-pmr735a-l6
```

## Change

`01-*.patch` compares the node with `of_find_node_by_path()` of the expected
path. The other admission checks stay as they are.

## Validation

Xiaomi Pad 7, Fedora Rawhide KDE, 7.3.6-53 plus the camera PLL0 layer, 2 December 2026:

- Before the patch, giving the two nodes their full name from a test module
  and binding them was enough: both rails registered and the OV13B10 probed.
- With the patch both rails register at boot and the rear sensor probes. RAW
  4208x3120 SGRBG10 at about 30 fps; the sensor colour-bar pattern is correct.
- `ldob14` (VAF) registers too. A lens driver for the rear module is not part
  of this change. POCO Pad X1 was not tested.

## Development note

The analysis, patch and tests were prepared with the AI assistant Claude Code
(Anthropic).
