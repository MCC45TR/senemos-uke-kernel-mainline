# Uke rear lens actuator

The fitted CN3927V uses the native V4L2 lens entity and the OV13B10's
read-only NVMEM provider. The Device Tree links the checked calibration cell
and the three fitted regulator providers to the existing CCI bus. Focus
requests use the range read from this unit's EEPROM. Runtime PM owns the
regulator votes and the fitted actuator parking sequence.

This source layer expects the cumulative 7.3.7 rear camera infrastructure.
