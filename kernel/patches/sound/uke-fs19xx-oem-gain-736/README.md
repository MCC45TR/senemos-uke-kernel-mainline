# Uke speaker gain 243 (Linux 7.3.6)

Date: 3 December 2026.

## Problem

The four FS19xx speaker amplifiers stopped at volume 223 (register 0x16,
-12 dB). 243 (-4.5 dB, the value Xiaomi's Android uses) needed the optional
`CONFIG_SND_SOC_FS19XX_UKE_QUALIFIED_GAIN`, which the recipe keeps disabled.
Linux speakers were therefore 7.5 dB quieter than Android at the amplifier.

## Change

`01-*.patch`:

- `fs19xx.c`: one ceiling, `FS19XX_VOL_MAX` = 243, which is also the start
  value. Removes `volume_limit`, the 223 tier and its `-EACCES` path.
- `sound/soc/codecs/Kconfig`: removes `SND_SOC_FS19XX_UKE_QUALIFIED_GAIN`.
- `sound/soc/qcom/Kconfig`: `SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC` no longer depends
  on it.

Unchanged: the amplifiers are powered only after the AudioReach protection
graph is configured (`fs19xx_power_on`), unmute still waits for it, and preset
tables cannot exceed the ceiling.

When this layer is used, the recipe's
`# CONFIG_SND_SOC_FS19XX_UKE_QUALIFIED_GAIN is not set` checks must be dropped,
because the symbol no longer exists.

## Validation

Xiaomi Pad 7, Fedora Rawhide KDE, 7.3.6-53-unstable. `snd-soc-fs19xx` rebuilt
out of tree from the patched source (W=1, no warnings) and installed in
`updates/`; not a full kernel build.

| | Result |
|---|---|
| `Digital Volume` after boot | range 0..243, value 243 on all four |
| Pink noise at 243, 3 min (sink 70 %) and 2 min (40 %) | no fault |
| Protection State / DSP Enable State | Running (4) / RX and TX enabled (4) at every sample |
| Coil temperature (DSP feedback) | 15-33 C at 70 % sink volume, 20-36 C at 100 %; same range as at 223 |
| Battery guard / prediction controls | unchanged |

The DSP reports its 25.0 C start value until the signal is loud enough to
measure; at 40 % sink volume pink noise stayed below that point.

Not tested: the limiter engaging, long playback, high ambient temperature,
low battery, POCO Pad X1.

## Development note

The analysis, patch and tests were prepared with the AI assistant Claude Code
(Anthropic).
