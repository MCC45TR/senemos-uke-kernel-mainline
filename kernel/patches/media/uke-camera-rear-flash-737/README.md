# Fitted Uke rear camera flash

The existing PMXR2230 pair on channels 1 and 4 keeps its two discrete torch
levels. The native camera DT graph uses the OEM flash ceiling of 250 mA per
channel and 300 ms and associates the lamp with the rear camera. The camera
flash interface uses the PMIC software strobe for the fitted pair.

The layer requires the merged camera rotation layer, the PMXR2230 cleanup
layer, and V4L2 flash LED class support when built for the rear camera.
Hardware acceptance includes torch continuity, flash fault reporting,
still-capture timing and the return to off after strobe.

[OEM Uke camera DT](https://github.com/MiCode/vendor_qcom_proprietary_camera-devicetree/blob/57d2135ee6909ffb7d288a7dc4d82c85d95fc10d/uke-sm8635-camera-sensor.dtsi)
