// SPDX-License-Identifier: GPL-2.0-only
struct qcom_battmgr_uke_observation {
	enum qcom_battmgr_uke_observation_kind kind;
	bool mifc_online;
	u64 instance;
	u32 generation, firmware, source, settings;
	unsigned long deadline;
};
