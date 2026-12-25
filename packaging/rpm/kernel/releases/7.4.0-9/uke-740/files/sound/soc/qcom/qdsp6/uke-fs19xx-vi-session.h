/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_FS19XX_VI_SESSION_H
#define UKE_FS19XX_VI_SESSION_H

#include <linux/soc/qcom/apr.h>

struct uke_vi_session;

#define UKE_VI_CHANNELS 4
#define UKE_VI_HALVES 2

struct uke_vi_halfword_stats {
	u16 positive;
	u16 negative;
	u16 peak;
};

struct uke_vi_word_stats {
	struct uke_vi_halfword_stats half[UKE_VI_HALVES];
	u16 agree;
	u16 oppose;
};

struct uke_vi_snapshot {
	unsigned int frames;
	s32 minimum[UKE_VI_CHANNELS];
	s32 maximum[UKE_VI_CHANNELS];
	struct uke_vi_word_stats words[UKE_VI_CHANNELS];
};

struct uke_vi_session *uke_vi_session_open(gpr_device_t *gdev, struct device *dma_dev);
int uke_vi_session_sample(struct uke_vi_session *session, struct uke_vi_snapshot *snapshot,
			  bool halfword_stats);

/* Only the graph owner may pass a successfully acknowledged CLOSE. Errors
 * leave the session and its DMA allocation owned by the caller.
 */
int uke_vi_session_close(struct uke_vi_session *session, bool *graph_closed);
void uke_vi_session_quarantine(struct uke_vi_session *session);

#endif
