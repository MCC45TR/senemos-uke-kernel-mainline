# Camera CRM votes that need PLL0 (Linux 7.3.6)

Date: 2 December 2026.

## Problem

On 7.3.6-53 the first CAMNOC bandwidth vote to the camera CRM timed out on
every boot, after 5 s. CCI probe then failed, so neither camera sensor appeared:

```
camcc-sm7675 ade0000.clock-controller: CRM vote timeout: kind=1 resource=0
camcc-sm7675 ade0000.clock-controller: CAMNOC timeout state: enabled=0x1 current=0x0 sequence=0x8000003c
Failed to prepare clk 'camnoc_axi': -5
i2c-qcom-cci ac15000.i2c: probe with driver i2c-qcom-cci failed with error -5
```

The vote is sent from `.prepare` and waits for its acknowledgement. Firmware
then switches the CAMNOC RCG to `cam_cc_pll0_out_even`, but CCF enables the
parent PLL only after the whole chain is prepared, so PLL0 was still off
(`cam_cc_pll0` enable count 0) while the vote waited.

The OEM CPAS node (Xiaomi Cliffs camera device tree) sets `fast_ahb_clk_src`,
which is fed by PLL0, before the CAMNOC clocks, and lists `cam_cc_pll0` itself.

## Change

`01-*.patch` enables PLL0 before a CRM vote of the CAMNOC, CSID and CPHY RX
clients, whose frequency tables use PLL0, and holds it until the vote is
withdrawn. PLL3 to PLL7 remain firmware-owned.

## Validation

Xiaomi Pad 7, Fedora Rawhide KDE, 7.3.6-53 with this change (unofficial COPR
test build, image only), RAM boot and then boot_a, 2 December 2026:

| | Before | After |
|---|---|---|
| CAMNOC vote | timeout after 5 s | acknowledged, CCI probed |
| Sensors | none | OV08D10 (front) and OV13B10 (rear, with the rail layer) |
| RAW capture | - | front 3280x2460 SBGGR10 30 fps, rear 4208x3120 SGRBG10 about 30 fps |
| Sensor colour-bar test patterns | - | correct on both |
| Open and close | - | 10 of 10 complete |
| PLL0 when idle | - | off (enable count 0) |
| `systemd-analyze` total | 17.6 s | 13.8 s |

Before the patch, holding PLL0 enabled from a test module had the same effect:
CCI probed 66 ms after loading. POCO Pad X1 was not tested.

## Development note

The analysis, patch and tests were prepared with the AI assistant Claude Code
(Anthropic).
