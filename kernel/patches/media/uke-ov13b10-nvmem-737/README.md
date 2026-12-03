# OV13B10 rear camera calibration

The fitted Uke OV13B10 exposes its factory EEPROM as a read-only,
root-only NVMEM device. The provider and the camera's private calibration
attribute share the bounded CCI transfer and runtime power path.

The layer follows the cumulative 7.3.7 camera crop and flip fixes.
An NVMEM layout can describe the fitted calibration cells for camera
components that consume them.
