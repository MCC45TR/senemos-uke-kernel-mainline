# Linux 7.4 camera and FastRPC integration

Use `integrate-740.sh PATH/uke-740 RELEASE` in the cumulative source staging
directory after setting the two release checks. The layer expects the existing
persist and EVA wrappers. It applies only to the recorded driver revisions
and restores the three originals after the child command exits.

The SM7675 full VFE accepts a packed RAW10 plane with a 256-byte aligned base,
a contiguous mapped DMA span, zero offset and a 16-byte aligned stride.
The writer uses explicit line dimensions for native and padded pitch.
Other receivers retain the inherited mode. FastRPC uses Linux 7.4 invocation
and response handling with the Uke device, DMA and admission rules.

Run `check.sh TREE` on the patched sources for host-only checks. Module loading
does not test the camera, DSP or physical peripherals.
