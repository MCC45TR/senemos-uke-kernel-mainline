/* SPDX-License-Identifier: GPL-2.0 */
#ifndef QC_MSM_CAMSS_VFE_880_PP_H
#define QC_MSM_CAMSS_VFE_880_PP_H

#include <linux/types.h>

struct camss_params_color_correct;
struct camss_params_ife_black_level;
struct camss_params_ife_demosaic;
struct camss_params_wb_gain;
struct vfe_device;
struct vfe_awb_grid;
struct v4l2_rect;

struct vfe_line;

void vfe_880_set_crop_position(struct vfe_device *vfe,
			       const struct v4l2_rect *crop);
void vfe_880_setup_pixel_pipe(struct vfe_device *vfe, struct vfe_line *line,
			      u32 width, u32 height, bool ten_bit);
void vfe_880_set_wb_gain(struct vfe_device *vfe,
			 const struct camss_params_wb_gain *wb);
void vfe_880_set_color_correction(struct vfe_device *vfe,
				  const struct camss_params_color_correct *cc);
void vfe_880_set_black_level(struct vfe_device *vfe,
			     const struct camss_params_ife_black_level *cfg);
void vfe_880_set_demosaic_edges(struct vfe_device *vfe,
			       const struct camss_params_ife_demosaic *cfg);
void vfe_880_set_aec_bhist_region(struct vfe_device *vfe, u32 h_offset,
				  u32 v_offset, u32 h_num, u32 v_num);

int vfe_880_awb_build_grid(struct vfe_awb_grid *grid, u32 width, u32 height);
void vfe_880_awb_prepare(struct vfe_device *vfe, const struct vfe_awb_grid *grid);
void vfe_880_awb_enable(struct vfe_device *vfe, bool enable);

#endif
