# Fitted OV13B10 binned mode

The fitted four-lane Uke camera adds a 2104×1184 RAW10 mode with a
281.6 MHz CSI-2 link. Its register sequence follows the OEM binned
profile and keeps the native GRBG orientation. The rear endpoint
lists the two supported link frequencies. Legacy firmware supplies
only the first frequency and retains the earlier mode list.

Apply this layer after the fitted 4208×2352 window and rear flash
association layers.
