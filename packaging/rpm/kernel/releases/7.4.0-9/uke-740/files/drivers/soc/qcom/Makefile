# SPDX-License-Identifier: GPL-2.0
CFLAGS_rpmh-rsc.o := -I$(src)
CFLAGS_rpmh-uke-rsc.o := -I$(src)
CFLAGS_qcom_aoss.o := -I$(src)
obj-$(CONFIG_QCOM_AOSS_QMP) +=	qcom_aoss.o
obj-$(CONFIG_QCOM_GENI_SE) +=	qcom-geni-se.o
obj-$(CONFIG_QCOM_COMMAND_DB) += cmd-db.o
obj-$(CONFIG_QCOM_GSBI)	+=	qcom_gsbi.o
obj-$(CONFIG_QCOM_MDT_LOADER)	+= mdt_loader.o
obj-$(CONFIG_QCOM_OCMEM)	+= ocmem.o
obj-$(CONFIG_QCOM_PD_MAPPER)	+= qcom_pd_mapper.o
obj-$(CONFIG_QCOM_PDR_HELPERS)	+= pdr_interface.o
obj-$(CONFIG_QCOM_PDR_MSG)	+= qcom_pdr_msg.o
obj-$(CONFIG_QCOM_PMIC_GLINK)	+= pmic_glink.o
obj-$(CONFIG_QCOM_PMIC_GLINK)	+= pmic_glink_altmode.o
obj-$(CONFIG_QCOM_PMIC_PDCHARGER_ULOG)	+= pmic_pdcharger_ulog.o
CFLAGS_pmic_pdcharger_ulog.o	:=  -I$(src)
obj-$(CONFIG_QCOM_QMI_TMD) += qmi_tmd.o
obj-$(CONFIG_QCOM_QMI_HELPERS)	+= qmi_helpers.o
qmi_helpers-y	+= qmi_encdec.o qmi_interface.o
obj-$(CONFIG_QCOM_RAMP_CTRL)	+= ramp_controller.o
obj-$(CONFIG_QCOM_RMTFS_MEM)	+= rmtfs_mem.o
obj-$(CONFIG_QCOM_RPM_MASTER_STATS)	+= rpm_master_stats.o
obj-$(CONFIG_QCOM_RPMH)		+= qcom_rpmh.o
ifeq ($(CONFIG_QCOM_RPMH_UKE),y)
qcom_rpmh-y += rpmh-uke-rsc.o rpmh-uke.o
else
qcom_rpmh-y += rpmh-rsc.o rpmh.o
endif
obj-$(CONFIG_QCOM_SMD_RPM)	+= rpm-proc.o smd-rpm.o
qcom_smem-y			+= smem.o smem_dramc.o
obj-$(CONFIG_QCOM_SMEM) +=	qcom_smem.o
obj-$(CONFIG_QCOM_SMEM_STATE) += smem_state.o
CFLAGS_smp2p.o := -I$(src)
obj-$(CONFIG_QCOM_SMP2P)	+= smp2p.o
obj-$(CONFIG_QCOM_SMSM)	+= smsm.o
obj-$(CONFIG_QCOM_SOCINFO)	+= socinfo.o
obj-$(CONFIG_QCOM_SPM)		+= spm.o
obj-$(CONFIG_QCOM_STATS)	+= qcom_stats.o
ifeq ($(CONFIG_ARM64)$(CONFIG_OF),yy)
obj-$(CONFIG_QCOM_STATS) += qcom_imem_boot_stats.o
ifeq ($(CONFIG_RPMSG),y)
obj-$(CONFIG_QCOM_STATS) += uke_sleepmon.o
endif
ifeq ($(CONFIG_RUST)$(CONFIG_DEBUG_FS),yy)
obj-$(CONFIG_QCOM_STATS) += uke_pm_vx.o
endif
endif
obj-$(CONFIG_QCOM_WCNSS_CTRL) += wcnss_ctrl.o
obj-$(CONFIG_QCOM_APR) += apr.o
obj-$(CONFIG_QCOM_LLCC) += llcc-qcom.o
obj-$(CONFIG_QCOM_KRYO_L2_ACCESSORS) +=	kryo-l2-accessors.o
obj-$(CONFIG_QCOM_ICC_BWMON)	+= icc-bwmon.o
qcom_ice-objs			+= ice.o
obj-$(CONFIG_QCOM_INLINE_CRYPTO_ENGINE)	+= qcom_ice.o
obj-$(CONFIG_QCOM_PBS) +=	qcom-pbs.o
obj-$(CONFIG_QCOM_UBWC_CONFIG) += ubwc_config.o

obj-$(CONFIG_QCOM_RPMH_UKE_KUNIT_TEST) += rpmh-uke-test.o
obj-$(CONFIG_QCOM_UKE_PLATFORM_PROFILE) += uke-platform-profile.o

obj-$(CONFIG_QCOM_UKE_MEMLAT) += uke-memlat.o

obj-$(CONFIG_ARCH_QCOM) += uke-audio-config-memory.o

ifeq ($(CONFIG_TRACING),y)
obj-$(CONFIG_QCOM_CPUCP_MBOX) += uke-cpucp-log.o
endif

obj-y += uke-face-vault.o

obj-y += uke-hwkm-luks.o

ifeq ($(CONFIG_QCOM_UKE_ABL_DT)$(CONFIG_RPMSG)$(CONFIG_ARM_ARCH_TIMER)$(CONFIG_PM),yyyy)
obj-y += uke-cdsprm.o
endif

ifeq ($(CONFIG_QCOM_UKE_ABL_DT),y)
obj-$(CONFIG_NVMEM_SPMI_SDAM) += uke-ocp.o
endif
