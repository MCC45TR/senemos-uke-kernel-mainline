# QCOM V4L2 flash probe cleanup

Apply on the prepared Linux 7.3.7 Uke source after the native-profile
flash cleanup and torch step patches. A failed final torch-clamp write now
unwinds registrations through the existing bounded cleanup.

Source replay passes against the exact prepared driver. This prepares the
driver for subsequent native camera flash qualification on Uke.
