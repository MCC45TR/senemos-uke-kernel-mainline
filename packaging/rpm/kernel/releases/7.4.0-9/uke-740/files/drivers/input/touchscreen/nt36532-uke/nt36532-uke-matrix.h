/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef NT36532_UKE_MATRIX_H
#define NT36532_UKE_MATRIX_H

#include "nt36532-uke-protocol.h"

#define NVT_UKE_ROWS 40
#define NVT_UKE_COLUMNS 60
#define NVT_UKE_CALIBRATION_FRAMES 32
/* Raw Uke multifinger peaks are weaker than the vendor processed-signal scale. */
#define NVT_UKE_PEAK_DOWN 100
#define NVT_UKE_PEAK_UP 70

struct nvt_uke_wet_state {
	u16 counter;
	u16 hold_frames;
	u8 dense_frames;
	bool counter_valid;
};

struct nvt_uke_matrix {
	s32 reference[NVT_UKE_NODES], delta[NVT_UKE_NODES];
	u16 parent[NVT_UKE_NODES];
	u32 columns[NVT_UKE_COLUMNS], rows[NVT_UKE_ROWS];
	unsigned int samples, quiet;
	struct nvt_uke_wet_state wet;
	bool wet_filter_enabled;
	bool edge_palm_filter;
};

void nvt_uke_matrix_reset(struct nvt_uke_matrix *matrix);
void nvt_uke_matrix_set_wet_filter(struct nvt_uke_matrix *matrix, bool enabled);
int nvt_uke_matrix_process(struct nvt_uke_matrix *matrix,
	const struct nvt_uke_frame *frame, u16 max_x, u16 max_y,
	struct nvt_uke_contacts *contacts);

#endif
