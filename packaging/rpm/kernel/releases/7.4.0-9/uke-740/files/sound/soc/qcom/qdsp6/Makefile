# SPDX-License-Identifier: GPL-2.0-only
snd-q6dsp-common-y := q6dsp-common.o q6dsp-lpass-ports.o q6dsp-lpass-clocks.o
snd-q6apm-y := q6apm.o audioreach.o topology.o uke-fs19xx-runtime.o
snd-q6apm-$(CONFIG_SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC) += uke-fs19xx-vi-port.o uke-fs19xx-vi-session.o

obj-$(CONFIG_SND_SOC_QDSP6_COMMON) += snd-q6dsp-common.o
obj-$(CONFIG_SND_SOC_QDSP6_CORE) += q6core.o
obj-$(CONFIG_SND_SOC_QDSP6_AFE) += q6afe.o
obj-$(CONFIG_SND_SOC_QDSP6_AFE_DAI) += q6afe-dai.o
obj-$(CONFIG_SND_SOC_QDSP6_AFE_CLOCKS) += q6afe-clocks.o
obj-$(CONFIG_SND_SOC_QDSP6_ADM) += q6adm.o
obj-$(CONFIG_SND_SOC_QDSP6_ROUTING) += q6routing.o
obj-$(CONFIG_SND_SOC_QDSP6_ASM) += q6asm.o
obj-$(CONFIG_SND_SOC_QDSP6_ASM_DAI) += q6asm-dai.o

obj-$(CONFIG_SND_SOC_QDSP6_APM) += snd-q6apm.o
obj-$(CONFIG_SND_SOC_QDSP6_APM_DAI) += q6apm-dai.o
obj-$(CONFIG_SND_SOC_QDSP6_APM_LPASS_DAI) += q6apm-lpass-dais.o
obj-$(CONFIG_SND_SOC_QDSP6_PRM) += q6prm.o
obj-$(CONFIG_SND_SOC_QDSP6_PRM_LPASS_CLOCKS) += q6prm-clocks.o
obj-$(CONFIG_SND_SOC_QDSP6_USB) += q6usb.o


snd-q6apm-y += uke-fs19xx-oob-backend.o

snd-q6apm-y += uke-fs19xx-readback.o

# The read-only checks are part of the shipping module.
snd-q6apm-$(CONFIG_RUST) += uke_fs19xx_pal_input.o

# Neither of these objects is installed.
always-$(CONFIG_RUST) += uke_fs19xx_pal.o uke-fs19xx-pal-runtime.o
CFLAGS_uke-fs19xx-pal-runtime.o += -DMODULE
