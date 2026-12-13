# O82 panel wake for Linux 7.3.6

This optional layer adapts [PR #64](https://github.com/MCC45TR/senemos-uke-kernel-mainline/pull/64) for the two O82 panel profiles. The default RPM recipe carries its existing wake behavior.

| OEM refresh profile | Change |
|---|---|
| `xiaomi,o82-36-02-0a` | Enable OEM ON and first-frame timing-switch batches. Set the `panel_xiaomi_o82.batched_on=N` boot parameter, or pass `batched_on=N` when loading the module, to select serial transmission. |
| `xiaomi,o82-42-02-0b` | Preserve existing batches. Narrow the supply-enable and panel GPIO power-up timer ranges while retaining the existing minimum delays. |

The backlight blank operation, supply-off and command waits, and DSI controller reset retain their existing behavior. The batching setting is read-only after load so panel preparation and first-frame work use the same setting.

Apply the layer around a build after the cumulative sources have been prepared, immediately before the build-payload command:

```sh
bash "$assets/build-with-layer.sh" "$kernel_tree" "$assets" <build-command> [args ...]
```

Here `assets` is the directory containing this README. The wrapper checks the exact input source and restores it when the wrapped command exits.

On Xiaomi Pad 7 with 36-02-0A, Shantil Khadatkar measured 250 ms with serial commands and 181 ms with OEM batches in `o82_prepare()` on an earlier candidate. The adapted layer's wake latency and physical behavior on POCO Pad X1 remain to be measured. [Contributor's measurements](https://github.com/MCC45TR/senemos-uke-kernel-mainline/pull/64)
