# Uke read-only factory records

Linux 7.4 on Xiaomi Uke exposes selected binary attributes under
`/sys/firmware/uke_persist/`. A reader needs host root and CAP_SYS_ADMIN
at each read, plus permission to read the original file. Values are private.
Do not include them in logs, issue reports, public images or RPMs.

The kernel checks the 32 MiB UFS partition named persist, its ext4 root
and the read-only, nosuid, nodev and noexec mount at /mnt/vendor/persist.
The operating system must use ro,noload. The driver never mounts a volume.
Read to EOF. The sysfs size is zero for variable-length data. An empty
record can be valid. Missing files, unsafe mounts, hard links, symlinks
and oversized records fail closed. Data is fetched on demand.

| Attributes | Representation |
|---|---|
| device_id, product_serial, factory_id, key_info | Exact .sno, .psno, .factory_id and opaque keyinfo records. The device ID denotes the factory serial. Keep the SoC serial, boot serial and system machine ID separate. |
| accel_cal, gyro_cal, light_cal, proximity_cal, sar_cal_count | Original sensor records. Check the SSC stream before using any correction. |
| sensor_list, sensor_list_full, sensor_missing | OEM sensor inventory records |
| panel_info, lut_srgb_d65, lut_srgb_d75, lut_p3_d65, lut_p3_d75 | Fitted panel token and original LUT text |
| input_xyz, validation_p3, validation_p3_d75 | Factory color measurements and validation reports |
| speaker_rdc, speaker_rdc_text | FS19xx binary and text calibration pair. Use the protected speaker runtime for playback. |
| ble_rssi_adjust | Raw BLE signal adjustment record |
| ats_1, ats_2, ats_16 | Eight-byte OEM time records. The driver leaves the RTC unchanged. |
| run_in_time, run_in_record, fdsd_st, fdsd_tp, rfs_server_info | OEM diagnostics and server metadata |
| qdss_agent, qdss_config, qdss_functions | Inert diagnostic script data. Never execute these records. |
| last_abnormal_poweroff | Latest matching timestamped entry in stability, with a 256-entry scan limit including dot entries |

The attributes retain the original encoding, including any terminal NUL,
line endings and binary fields. There is no write or execution interface.
Neither calibration selection nor clock or gain changes follow from reading
these records. Use the existing panel color, SSC and audio interfaces.
