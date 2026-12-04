# SIP1328 optical waveform

This layer adds an alternate IIO buffer scan to the fitted Uke
SIP1328 sensor. It uses the existing SSC stream and sensor identity.
The original seven-channel data remains available unchanged.

The decoder retains the original waveform count, status, metadata,
and source tick. The buffer reports optical samples in firmware
units with a separate scale. See the device ABI documentation for
storage, alignment and timing.

Apply after the cumulative 7.3.7 SSC direct-read ownership layer.
The source checks cover wire decoding, stream ownership, timing
order and scan padding.
