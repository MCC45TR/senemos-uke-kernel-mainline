// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <stdio.h>

typedef unsigned int u32;
typedef int irqreturn_t;
#define IRQ_HANDLED 1
#define IRQ_WAKE_THREAD 2
#define DP_DP_HPD_INT_MASK 15
#define READ_ONCE(x) (x)
#define drm_dbg_dp(...) ((void)0)
#define lockdep_assert_held(p) assert(*(p))
#define spin_lock_irqsave(l, f) do { assert(!*(l)); *(l) = true; (f) = 1; } while (0)
#define spin_unlock_irqrestore(l, f) do { assert(*(l) && (f)); *(l) = false; } while (0)
struct msm_dp_display_private {
	bool plugged_lock, irq_thread_lock, ctrl_irq_quiesced, cliffs;
	u32 hpd_isr_status, aux;
	int ctrl, panel;
};
static unsigned int masked, enabled, ack;
static bool msm_dp_display_uses_idle_aux(struct msm_dp_display_private *dp)
{
	return dp->cliffs;
}
#define msm_dp_ctrl_enable_irq(x) (++enabled)
#define msm_dp_ctrl_disable_irq(x) (++masked)
#define msm_dp_aux_get_hpd_intr_status(x) (x)
#define msm_dp_ctrl_isr(x,y) (++ack, IRQ_HANDLED)

#define SNDRV_PCM_TRIGGER_START 1
#define SNDRV_PCM_TRIGGER_RESUME 2
#define SNDRV_PCM_TRIGGER_PAUSE_RELEASE 3
#define SND_JACK_AVOUT 0x180
struct uke_speaker_data { struct { unsigned int status; } jack; };
struct snd_soc_pcm_runtime { struct uke_speaker_data *card; };
struct snd_pcm_substream { struct snd_soc_pcm_runtime *rtd; };
#define snd_soc_substream_to_rtd(s) ((s)->rtd)
#define snd_soc_card_get_drvdata(c) (c)
#include "extracted.inc"

int main(void)
{
	struct msm_dp_display_private dp = { .plugged_lock = true };
	struct uke_speaker_data data = {0};
	struct snd_soc_pcm_runtime rtd = { &data };
	struct snd_pcm_substream s = { &rtd };

	msm_dp_display_set_detached(&dp, true);
	assert(!masked && !dp.ctrl_irq_quiesced);
	dp.cliffs = true;
	assert(msm_dp_display_irq_handler(0, &dp) == IRQ_HANDLED && ack == 1);
	msm_dp_display_set_detached(&dp, true);
	msm_dp_display_set_detached(&dp, true);
	assert(masked == 1 && !enabled);
	for (int i = 0; i < 6000; i++)
		assert(msm_dp_display_irq_handler(0, &dp) == IRQ_HANDLED);
	dp.aux = 2;
	assert(msm_dp_display_irq_handler(0, &dp) == IRQ_WAKE_THREAD);
	assert(dp.hpd_isr_status == 2 && ack == 1);
	msm_dp_display_set_detached(&dp, false);
	msm_dp_display_set_detached(&dp, false);
	assert(enabled == 1 && !dp.ctrl_irq_quiesced);
	assert(msm_dp_display_irq_handler(0, &dp) == IRQ_WAKE_THREAD && ack == 2);
	assert(!dp.irq_thread_lock);
	for (int i = 1; i <= 3; i++) {
		data.jack.status = 0;
		assert(uke_dp_trigger(&s, i) == -ENODEV);
		assert(!uke_dp_trigger(&s, i + 3));
		data.jack.status = SND_JACK_AVOUT;
		assert(!uke_dp_trigger(&s, i));
	}
	puts("DP control interrupt, HPD wake, reconnect and jack trigger checks passed");
}
