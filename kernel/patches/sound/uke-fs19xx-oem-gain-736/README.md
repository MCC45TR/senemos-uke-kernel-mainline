# Uke FS19xx live gain protection

The FS19xx driver starts at gain 223 and clamps preset writes to that value.
The optional `SND_SOC_FS19XX_UKE_QUALIFIED_GAIN` setting remains disabled by
default. It permits a ceiling of 243 only on the protected Uke route.
Feedback diagnostics still depend on the conservative profile.

The final hardware writer requires a configured AudioReach protection graph
during muted setup of a qualified higher gain. Once the output is unmuted,
the writer requires the graph to be running. Loss of admission uses the
existing write-error handling to stop output. The amplifier power-up,
unmute, and fault handling gates remain in place.

This source layer requires the listed kernel post-patch input files.
Invoke `build-with-layer.sh KERNEL_TREE LAYER_DIRECTORY COMMAND [ARG...]`
to apply it for a wrapped build command. The wrapper verifies both sets
of hashes and restores the driver source after the command exits.

Higher gain remains subject to physical feedback and limiter validation
on the fitted board. Source validation does not establish that result.
