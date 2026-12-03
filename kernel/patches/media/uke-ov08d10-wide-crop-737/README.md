# Fitted OV08D10 3264×1836 window

The fitted two-lane front module supports a 3264×1836 RAW10 mode. The
mode programs the OEM banked crop and output height before the existing
sensor latch. V4L2 reports the visible crop and translates its frame
blanking to the fitted default sensor counter.

Apply this layer after the OV08D10 analogue gain limit.
