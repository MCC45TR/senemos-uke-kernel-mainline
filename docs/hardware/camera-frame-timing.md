# SM7675 image completion events

Use the main CAMSS PIX capture descriptor for the selected sensor. Identify
the sensor, active mode, orientation and crop from its media graph. Neither
the video node number nor the receiver index identifies the physical camera.

1. Subscribe with VIDIOC_SUBSCRIBE_EVENT, V4L2_EVENT_CAMSS_IPP_TIMING and
   zero flags and id. Unsupported drivers may reject this request.
2. Start capture on the same descriptor. Poll for POLLPRI and drain events
   with VIDIOC_DQEVENT. The subscription holds up to 16 events.
3. Copy the 64 bytes from u.data into struct camss_ipp_timing from
   linux/qcom-camss-config.h with memcpy. Match the image sequence, buffer
   index and truncated monotonic timestamp to VIDIOC_DQBUF. Discard old
   events at every stream transition and re-subscribe for a new route.
4. Require CAMSS_IPP_TIMING_VALID. Missing and ambiguous pairs cannot
   establish exposure timing. CAMSS_IPP_TIMING_PREVIOUS_SOF means that
   a later frame had started by the time the image completed.
5. Use completion_boot_ns with BOOTTIME acquisition timestamps. Translate
   the receiver ticks only with verified clock references. Calibrate the
   effective optical delay separately at fixed sensor settings.

Only the owner of the streaming queue receives these events. No extra
sensor access or clock configuration is needed. The event does not change
the image timestamp, select a gyro rate or perform motion compensation.
RDI, metadata and secondary image nodes do not provide this event.
