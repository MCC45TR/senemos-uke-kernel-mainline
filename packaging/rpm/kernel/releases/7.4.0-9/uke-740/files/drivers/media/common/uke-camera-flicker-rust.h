/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_FLICKER_KERNEL_FFI_H
#define UKE_FLICKER_KERNEL_FFI_H

#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stddef.h>
#include <stdint.h>
typedef uint64_t u64;
typedef uint32_t u32;
typedef int32_t s32;
typedef uint8_t u8;

#ifndef _MEDIA_UKE_CAMERA_FLICKER_H
enum uke_flicker_camera {
	UKE_FLICKER_FRONT = 0,
	UKE_FLICKER_REAR = 1,
};
#endif
#endif

/* All calls are serialized by the owning driver. Callbacks cannot reenter. */
struct uke_flicker_ops {
	void *context;
	int (*start)(void *context);
	void (*stop)(void *context);
	int (*shutter)(void *context, u32 camera, u32 optical_hz);
};

size_t uke_flicker_state_size(void);
size_t uke_flicker_state_align(void);
/* Return 1 for valid Auto calibration, 0 for manual controls, or -errno. */
int uke_flicker_init(void *state, size_t bytes, u32 rate_millihz,
		     u32 minimum_modulation_ppm, s32 saturation);

/* Mode values are V4L2_CID_POWER_LINE_FREQUENCY_* (0 through 3). */
int uke_flicker_policy(void *state, const struct uke_flicker_ops *ops,
		       u32 route, u32 mode);
int uke_flicker_stream(void *state, const struct uke_flicker_ops *ops,
		       u32 route, u32 active);

/* Ingest on a worker; a true return signals a new decision, not I2C success. */
int uke_flicker_ingest(void *state, const u8 *scan, size_t bytes);
int uke_flicker_expire(void *state, u64 now_ns);
int uke_flicker_discontinuity(void *state);
int uke_flicker_apply(void *state, const struct uke_flicker_ops *ops, u32 route);

#endif
