# IFE860 white balance and black level

This proposed Linux 7.3.7 source layer extends the fitted startup
white balance in the signed 7.3.7-27 source. It validates the white
balance statistics grid before programming the IFE860 pixel pipe.
It also adds a frame parameter for manual black-level correction
on the Uke hardware RAW10-to-NV12 stream.

Apply the layer after the existing IFE860 frame metadata source
and before the kernel compile. The wrapper verifies the expected
source before and after applying the patch and restores the input
files when the build exits. The extracted black-level fixture can
be run with the prepared source directory and the matching Linux
7.3.7 kernel source tree.

The source was checked with Fedora Clang 23.1.7 for AArch64 on
4 December 2026. Signed inclusion and physical capture with the
new frame parameter are pending. The Fedora Software ISP preview
uses its own black-level calculation.

The same layer makes rear lens power ownership follow the file
handle that issues a successful focus command. A passive camera
discovery or event subscription does not keep the actuator awake
after the active focus client closes. The lens retains the fitted
range and returns to its established park path on the final focus
reference. Use the wrapper's built-in check for passive handles,
overlapping focus clients and failed commands.

The OV13B10 2104 × 1184 mode also keeps the fitted mode's horizontal
window offset when enabling the mirrored readout. The change is scoped
to that mode. The AArch64 build and register transaction checks passed.
Optical phase with the proposed offset still needs tablet verification.
