// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2019-2020, The Linux Foundation. All rights reserved.
 * Copyright (c) 2022, Linaro Ltd
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */
#include <linux/auxiliary_bus.h>
#include <linux/capability.h>
#include <linux/cred.h>
#include <linux/kstrtox.h>
#include <linux/devm-helpers.h>
#include <linux/module.h>
#include <linux/iio/consumer.h>
#include <linux/iio/types.h>
#include <linux/fs.h>
#include <linux/kref.h>
#include <linux/miscdevice.h>
#include <linux/mutex.h>
#include <linux/nvmem-consumer.h>
#include <linux/notifier.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/power_supply.h>
#include <linux/power/uke-pack-voltage.h>
#include <linux/power/uke-typec.h>
#include <linux/property.h>
#include <linux/reboot.h>
#include <linux/remoteproc/qcom_rproc.h>
#include <linux/soc/qcom/pdr.h>
#include <linux/soc/qcom/pmic_glink.h>
#include <linux/math.h>
#include <linux/math64.h>
#include <linux/units.h>
#include <linux/uaccess.h>
#include <linux/ktime.h>
#include <linux/pm.h>
#include <linux/pid.h>
#include <linux/sched.h>
#include <linux/sched/signal.h>
#include <linux/spinlock.h>
#include <linux/wait.h>
#include <linux/workqueue.h>
#include <drm/uke-o82-charge-screen.h>

#if IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_MIFC_BROKER)
#include "uke-mi-fc2.h"
#endif

#define BATTMGR_CHEMISTRY_LEN	4
#define BATTMGR_STRING_LEN	128
#define BATTMGR_UKE_INITIAL_SERVICE_MS	1000
#define BATTMGR_UKE_EVENT_POWER_NS	(2 * NSEC_PER_MSEC)
#define BATTMGR_UKE_STATUS_PUBLISH_MS	500

enum qcom_battmgr_variant {
	QCOM_BATTMGR_SC8280XP,
	QCOM_BATTMGR_SM8350,
	QCOM_BATTMGR_SM8550,
	QCOM_BATTMGR_X1E80100,
	QCOM_BATTMGR_UKE,
};

#define BATTMGR_BAT_STATUS		0x1

#define BATTMGR_REQUEST_NOTIFICATION	0x4
#define BATTMGR_SHUTDOWN_REQUEST	0x37

static bool uke_shutdown_notify;
module_param(uke_shutdown_notify, bool, 0444);
MODULE_PARM_DESC(uke_shutdown_notify, "Send the fitted Uke PMIC shutdown notification on orderly restart or poweroff");

static bool uke_focus_pen_304_observe;
module_param(uke_focus_pen_304_observe, bool, 0400);
MODULE_PARM_DESC(uke_focus_pen_304_observe, "Permit fitted Uke OS3.0.304.0 Focus Pen dock telemetry reads");

/* Secondary gauge IDs differ on later firmware. Never discover them by probing. */
static bool uke_dual_gauge_304_observe;
module_param(uke_dual_gauge_304_observe, bool, 0400);
MODULE_PARM_DESC(uke_dual_gauge_304_observe,
		 "Request paired observations on a qualified Uke gauge profile");

#define BATTMGR_NOTIFICATION		0x7
#define NOTIF_BAT_PROPERTY		0x30
#define NOTIF_USB_PROPERTY		0x32
#define NOTIF_WLS_PROPERTY		0x34
#define NOTIF_BAT_STATUS		0x80
#define NOTIF_BAT_INFO			0x81
#define NOTIF_BAT_CHARGING_STATE	0x83

#define BATTMGR_BAT_INFO		0x9

#define BATTMGR_BAT_DISCHARGE_TIME	0xc

#define BATTMGR_BAT_CHARGE_TIME		0xd

#define BATTMGR_BAT_PROPERTY_GET	0x30
#define BATTMGR_BAT_PROPERTY_SET	0x31
#define BATT_STATUS			0
#define BATT_HEALTH			1
#define BATT_PRESENT			2
#define BATT_CHG_TYPE			3
#define BATT_CAPACITY			4
#define BATT_SOH			5
#define BATT_VOLT_OCV			6
#define BATT_VOLT_NOW			7
#define BATT_VOLT_MAX			8
#define BATT_CURR_NOW			9
#define BATT_CHG_CTRL_LIM		10
#define BATT_CHG_CTRL_LIM_MAX		11
#define BATT_TEMP			12
#define BATT_TECHNOLOGY			13
#define BATT_CHG_COUNTER		14
#define BATT_CYCLE_COUNT		15
#define BATT_CHG_FULL_DESIGN		16
#define BATT_CHG_FULL			17
#define BATT_MODEL_NAME			18
#define BATT_TTF_AVG			19
#define BATT_TTE_AVG			20
#define BATT_RESISTANCE			21
#define BATT_POWER_NOW			22
#define BATT_POWER_AVG			23
#define UKE_BATT_FCC_WIRE		12
#define UKE_BATT_POWER_NOW_WIRE		23
#define BATT_CHG_CTRL_EN		24
#define BATT_CHG_CTRL_START_THR		25
#define BATT_CHG_CTRL_END_THR		26

#define BATTMGR_USB_PROPERTY_GET	0x32
#define BATTMGR_USB_PROPERTY_SET	0x33
#define USB_ONLINE			0
#define USB_VOLT_NOW			1
#define USB_VOLT_MAX			2
#define USB_CURR_NOW			3
#define USB_MOISTURE_EN			8
#define USB_MOISTURE_STATUS		9
/* Exact OS3.0.304.0 stock module: fixed XM input_suspend, not a raw API. */
#define UKE_INPUT_SUSPEND_GET		0x50
#define UKE_INPUT_SUSPEND_SET		0x51
#define UKE_INPUT_SUSPEND_PROPERTY	53

/* Fixed read properties from the fitted Uke OS3.0.304.0 charger module. */
enum uke_xm_status_property {
	UKE_XM_REAL_TYPE = 8,
	UKE_XM_CONNECTOR_TEMP = 2,
	UKE_XM_CONNECTOR_TEMP2 = 3,
	UKE_XM_PACK_AUTHENTIC = 4,
	UKE_XM_BATTERY_ADAPTER_MATCH = 5,
	UKE_XM_NTC_ALARM = 11,
	UKE_XM_PD_VERIFY_PROCESS = 19,
	UKE_XM_PD_CURRENT_STATE = 28,
	UKE_XM_ADAPTER_ID = 29,
	UKE_XM_ADAPTER_SVID = 30,
	UKE_XM_PD_VERIFIED = 31,
	UKE_XM_PD_PDO2 = 32,
	UKE_XM_UVDM_STATE = 33,
	UKE_XM_CP_MODE = 35,
	UKE_XM_CP_PRIMARY = 36,
	UKE_XM_CP_SECONDARY = 37,
	UKE_XM_CP_PRIMARY_IBUS = 38,
	UKE_XM_CP_SECONDARY_IBUS = 39,
	UKE_XM_CP_VBUS = 41,
	UKE_XM_CC_ORIENTATION = 52,
	UKE_XM_FAST_CHARGE_MODE = 54,
	UKE_XM_NIGHT_CHARGING = 55,
	UKE_XM_APDO_MAX = 60,
	UKE_XM_POWER_CLASS = 61,
	UKE_XM_PEN_SOC = 99,
	UKE_XM_PEN_TX_SS = 106,
	UKE_XM_PEN_PLACE_ERR = 107,
	/* The Uke firmware uses 110. Keep 126 reserved for CC short detection. */
	UKE_XM_SHUTDOWN_DELAY = 110,
	UKE_XM_SPORT_MODE = 122,
	UKE_XM_CC_SHORT_VBUS = 126,
	UKE_XM_SMART_CHG = 130,
	UKE_XM_SMART_SIC_MODE = 133,
	UKE_XM_FG1_QMAX = 181,
	UKE_XM_FG1_RM = 182,
	UKE_XM_FG1_FCC = 183,
	UKE_XM_FG1_SOH = 184,
	UKE_XM_FG1_FCC_SOH = 185,
	UKE_XM_FG1_CYCLE = 186,
	UKE_XM_FG1_CURRENT_MAX = 188,
	UKE_XM_FG1_VOL_MAX = 189,
	UKE_XM_FG1_RSOC = 194,
	/* 196 and 197 are generic cached slots, not live cell voltage GETs. */
	UKE_XM_FG1_TEMP_MAX = 198,
	UKE_XM_FG1_TIME_HT = 200,
	UKE_XM_FG1_TIME_OT = 201,
	UKE_XM_MAX_LIFE_VOL = 205,
	UKE_XM_MAX_LIFE_TEMP = 206,
	UKE_XM_OVER_VOL_DURATION = 207,
	UKE_XM_FG2_RM = 210,
	UKE_XM_FG2_FCC = 211,
	UKE_XM_FG2_SOH = 212,
	UKE_XM_FG2_CYCLE = 213,
	UKE_XM_FG2_RSOC = 217,
	UKE_XM_FG1_IBATT = 220,
	UKE_XM_FG2_IBATT = 221,
	UKE_XM_FG1_VOL = 222,
	UKE_XM_FG2_VOL = 223,
	UKE_XM_FG1_TEMP = 224,
	UKE_XM_FG2_TEMP = 225,
	UKE_XM_HANDLE_STATE = 261,
	UKE_XM_HANDLE_STOP_CHARGING = 262,
	UKE_XM_BQ2597X_BUS_DELTA = 40,
	UKE_XM_BQ2597X_BATTERY_PRESENT = 42,
	UKE_XM_BQ2597X_SLAVE_BATTERY_PRESENT = 43,
	UKE_XM_BQ2597X_BATTERY_VOLTAGE = 44,
	UKE_XM_SOC_DECIMAL = 57,
	UKE_XM_SOC_DECIMAL_RATE = 58,
	UKE_XM_SMART_BATT = 119,
	UKE_XM_SMART_FV = 120,
	UKE_XM_AVERAGE_CURRENT = 140,
	UKE_XM_AVERAGE_TEMPERATURE = 141,
	UKE_XM_GET_REMAINING_TIME = 149,
	UKE_XM_FG1_GET_DESIGN_CAPACITY = 179,
	UKE_XM_FG2_GET_DESIGN_CAPACITY = 180,
	UKE_XM_FG1_FAST_CHARGE = 187,
	UKE_XM_FG1_SOC = 218,
	UKE_XM_FG2_SOC = 219,
	UKE_XM_FG2_QMAX = 231,
	UKE_XM_FG1_IMAX = 236,
	UKE_XM_DOD_COUNT = 241,
	UKE_XM_DOD_COUNTLT = 242,
	UKE_XM_SOH_NEW = 244,
	UKE_XM_LPD_SBU1 = 248,
	UKE_XM_LPD_SBU2 = 249,
	UKE_XM_LPD_CC1 = 250,
	UKE_XM_LPD_CC2 = 251,
	UKE_XM_LPD_DP = 254,
	UKE_XM_LPD_DM = 255,
	UKE_XM_MAX_TEMP_OCCUR_TIME = 258,
	UKE_XM_RUN_TIME = 259,
	UKE_XM_MAX_TEMP_TIME = 260,
	UKE_XM_QBG_CURR = 266,
	UKE_XM_CHIP_OK = 6,
	UKE_XM_THERMAL_SCENE = 10,
	UKE_XM_CHARGER_USER_VALUE_MAP = 12,
	UKE_XM_TWO_NTC_PARAMETER1 = 13,
	UKE_XM_TWO_NTC_PARAMETER2 = 14,
	UKE_XM_TWO_NTC_PARAMETER3 = 15,
	UKE_XM_TWO_NTC_PARAMETER4 = 16,
	UKE_XM_TWO_NTC_PARAMETER5 = 17,
	UKE_XM_TWO_NTC_PARAMETER6 = 18,
	UKE_XM_USBINTERFACE = 56,
	UKE_XM_CID_STATUS = 128,
	UKE_XM_HAS_DP = 246,
	UKE_XM_LPD_CONTROL = 247,
	UKE_XM_CALC_RVALUE = 253,
	UKE_XM_AFP_TEMP = 125,
	UKE_XM_FG1_TSIM = 190,
	UKE_XM_FG1_TAMBIENT = 191,
	UKE_XM_FG1_TREMQ = 192,
	UKE_XM_FG1_TFULLQ = 193,
	UKE_XM_FG1_AI = 195,
	UKE_XM_FG2_TEMP_MAX = 199,
	UKE_XM_TYPEC_MODE = 113,
	UKE_XM_THERMAL_REMOVE = 112,
	UKE_XM_CC_TOGGLE = 129,
	UKE_XM_OPEN_LOADSW = 134,
	UKE_XM_PEN_HALL3 = 100,
	UKE_XM_PEN_HALL4 = 101,
	UKE_XM_PEN_HALL3_S = 102,
	UKE_XM_PEN_HALL4_S = 103,
	UKE_XM_PEN_PPE_HALL_N = 104,
	UKE_XM_PEN_PPE_HALL_S = 105,
	UKE_XM_TX_IOUT = 97,
	UKE_XM_TX_VOUT = 98,
};
#define USB_CURR_MAX			4
#define USB_INPUT_CURR_LIMIT		5
#define USB_TYPE			6
#define USB_ADAP_TYPE			7
#define USB_MOISTURE_DET_EN		8
#define USB_MOISTURE_DET_STS		9
#define UKE_USB_REAL_TYPE		11
#define UKE_USB_TYPEC_COMPLIANT		12

#define BATTMGR_WLS_PROPERTY_GET	0x34
#define BATTMGR_WLS_PROPERTY_SET	0x35
#define WLS_ONLINE			0
#define WLS_VOLT_NOW			1
#define WLS_VOLT_MAX			2
#define WLS_CURR_NOW			3
#define WLS_CURR_MAX			4
#define WLS_TYPE			5
#define WLS_BOOST_EN			6

#define BATTMGR_CHG_CTRL_LIMIT_EN	0x48
#define CHARGE_CTRL_START_THR_MIN	50
#define CHARGE_CTRL_START_THR_MAX	95
#define CHARGE_CTRL_END_THR_MIN		55
#define CHARGE_CTRL_END_THR_MAX		100
#define CHARGE_CTRL_DELTA_SOC		5

struct qcom_battmgr_enable_request {
	struct pmic_glink_hdr hdr;
	__le32 battery_id;
	__le32 power_state;
	__le32 low_capacity;
	__le32 high_capacity;
};

struct qcom_battmgr_property_request {
	struct pmic_glink_hdr hdr;
	__le32 battery;
	__le32 property;
	__le32 value;
};

#define UKE_XM_MIFC_VERSION		20
#define UKE_XM_MIFC_VOLTAGE		21
#define UKE_XM_MIFC_TEMPERATURE		22
#define UKE_XM_MIFC_PEER_RESULT		25
#define UKE_XM_MIFC_SEED		23
#define UKE_XM_MIFC_AUTHENTICATION	24
#define UKE_MIFC_PAYLOAD_SIZE		16

enum qcom_battmgr_uke_mifc_step {
	UKE_MIFC_NO_STEP,
	UKE_MIFC_WRITE_SEED,
	UKE_MIFC_WRITE_CHALLENGE,
	UKE_MIFC_READ_REPLY,
};

enum qcom_battmgr_uke_mifc_scalar_step {
	UKE_MIFC_SCALAR_NONE,
	UKE_MIFC_QUERY_VERSION,
	UKE_MIFC_QUERY_VOLTAGE,
	UKE_MIFC_QUERY_TEMPERATURE,
	UKE_MIFC_VERIFY_START,
	UKE_MIFC_REJECT_PEER,
	UKE_MIFC_ACCEPT_PEER,
	UKE_MIFC_VERIFY_STOP,
};

struct qcom_battmgr_uke_mifc_payload {
	u8 data[UKE_MIFC_PAYLOAD_SIZE];
};

struct qcom_battmgr_uke_mifc_message {
	struct pmic_glink_hdr hdr;
	__le32 property;
	struct qcom_battmgr_uke_mifc_payload payload;
};

static_assert(sizeof(struct qcom_battmgr_uke_mifc_message) == 32);

struct qcom_battmgr_update_request {
	struct pmic_glink_hdr hdr;
	__le32 battery_id;
};

struct qcom_battmgr_charge_time_request {
	struct pmic_glink_hdr hdr;
	__le32 battery_id;
	__le32 percent;
	__le32 reserved;
};

struct qcom_battmgr_discharge_time_request {
	struct pmic_glink_hdr hdr;
	__le32 battery_id;
	__le32 rate; /* 0 for current rate */
	__le32 reserved;
};

struct qcom_battmgr_charge_ctrl_request {
	struct pmic_glink_hdr hdr;
	__le32 enable;
	__le32 target_soc;
	__le32 delta_soc;
};

struct qcom_battmgr_message {
	struct pmic_glink_hdr hdr;
	union {
		struct {
			__le32 property;
			__le32 value;
			__le32 result;
		} intval;
		struct {
			__le32 property;
			struct qcom_battmgr_uke_mifc_payload payload;
		} xm_wide;
		struct {
			__le32 property;
			char model[BATTMGR_STRING_LEN];
		} strval;
		struct {
			/*
			 * 0: mWh
			 * 1: mAh
			 */
			__le32 power_unit;
			__le32 design_capacity;
			__le32 last_full_capacity;
			/*
			 * 0 nonrechargable
			 * 1 rechargable
			 */
			__le32 battery_tech;
			__le32 design_voltage; /* mV */
			__le32 capacity_low;
			__le32 capacity_warning;
			__le32 cycle_count;
			/* thousandth of percent */
			__le32 accuracy;
			__le32 max_sample_time_ms;
			__le32 min_sample_time_ms;
			__le32 max_average_interval_ms;
			__le32 min_average_interval_ms;
			/* granularity between low and warning */
			__le32 capacity_granularity1;
			/* granularity between warning and full */
			__le32 capacity_granularity2;
			/*
			 * 0: no
			 * 1: cold
			 * 2: hot
			 */
			__le32 swappable;
			__le32 capabilities;
			char model_number[BATTMGR_STRING_LEN];
			char serial_number[BATTMGR_STRING_LEN];
			char battery_type[BATTMGR_STRING_LEN];
			char oem_info[BATTMGR_STRING_LEN];
			char battery_chemistry[BATTMGR_CHEMISTRY_LEN];
			char uid[BATTMGR_STRING_LEN];
			__le32 critical_bias;
			u8 day;
			u8 month;
			__le16 year;
			__le32 battery_id;
		} info;
		struct {
			/*
			 * BIT(0) discharging
			 * BIT(1) charging
			 * BIT(2) critical low
			 */
			__le32 battery_state;
			/* mWh or mAh, based on info->power_unit */
			__le32 capacity;
			__le32 rate;
			/* mv */
			__le32 battery_voltage;
			/*
			 * BIT(0) power online
			 * BIT(1) discharging
			 * BIT(2) charging
			 * BIT(3) battery critical
			 */
			__le32 power_state;
			/*
			 * 1: AC
			 * 2: USB
			 * 3: Wireless
			 */
			__le32 charging_source;
			__le32 temperature;
		} status;
		__le32 time;
		__le32 notification;
	};
};

#define BATTMGR_CHARGING_SOURCE_AC	1
#define BATTMGR_CHARGING_SOURCE_USB	2
#define BATTMGR_CHARGING_SOURCE_WIRELESS 3

enum qcom_battmgr_unit {
	QCOM_BATTMGR_UNIT_mWh = 0,
	QCOM_BATTMGR_UNIT_mAh = 1
};

struct qcom_battmgr_info {
	bool valid;

	bool present;
	unsigned int charge_type;
	unsigned int design_capacity;
	unsigned int last_full_capacity;
	unsigned int voltage_max_design;
	unsigned int voltage_max;
	unsigned int capacity_low;
	unsigned int capacity_warning;
	unsigned int cycle_count;
	unsigned int charge_count;
	unsigned int charge_ctrl_start;
	unsigned int charge_ctrl_end;
	char model_number[BATTMGR_STRING_LEN];
	char serial_number[BATTMGR_STRING_LEN];
	char oem_info[BATTMGR_STRING_LEN];
	unsigned char technology;
	unsigned char day;
	unsigned char month;
	unsigned short year;
};

struct qcom_battmgr_status {
	unsigned int status;
	unsigned int health;
	unsigned int capacity;
	unsigned int percent;
	int current_now;
	int power_now;
	unsigned int voltage_now;
	unsigned int voltage_ocv;
	unsigned int temperature;
	unsigned int resistance;
	unsigned int soh_percent;

	unsigned int discharge_time;
	unsigned int charge_time;
};

struct qcom_battmgr_ac {
	bool online;
};

struct qcom_battmgr_usb {
	bool online;
	unsigned int voltage_now;
	unsigned int voltage_max;
	unsigned int current_now;
	unsigned int current_max;
	unsigned int current_limit;
	u32 adapter_type;
	u32 moisture_enabled, moisture_status;
	unsigned int usb_type;
	/* Raw legacy USB wire6 observation; not OEM adapter wire7/XM real_type. */
	u32 type_raw, type_generation, type_firmware, type_source;
	u64 type_received_ns;
};

struct qcom_battmgr_wireless {
	bool online;
	unsigned int voltage_now;
	unsigned int voltage_max;
	unsigned int current_now;
	unsigned int current_max;
};

/* No transaction ID is echoed by the Uke firmware. */
struct qcom_battmgr_uke_transaction {
	spinlock_t lock;
	bool pending;
	bool desynced;
	bool mifc_wide;
	bool mifc_scalar;
	bool mifc_uncertain;
	bool suspended;
	bool removing;
	u32 generation;
	u32 firmware_generation;
	u32 source_generation;
	u32 settings_generation;
	u32 opcode;
	u32 property;
	u32 raw_result;
	struct pmic_glink_session ready_session;
	struct pmic_glink_session request_session;
	unsigned long deadline;
	u64 receipt_ns;
	u64 instance_ns;
	size_t response_len;
	struct qcom_battmgr_message response;
};

enum qcom_battmgr_uke_observation_kind {
	UKE_OBSERVE_MIFC,
	UKE_OBSERVE_MIFC_WIDE,
	UKE_OBSERVE_MIFC_SCALAR,
	UKE_OBSERVE_WIRED_RECHARGE,
	UKE_OBSERVE_PUMPS,
	UKE_OBSERVE_FG1,
	UKE_OBSERVE_SHUTDOWN_DELAY,
	UKE_OBSERVE_PEN_DOCK,
	UKE_OBSERVE_FG_AGING,
	UKE_OBSERVE_FG_STRESS,
	UKE_OBSERVE_FG_LIFETIME,
	UKE_OBSERVE_DUAL_AGING,
	UKE_OBSERVE_DUAL_STATE,
	UKE_OBSERVE_PAIR,
	UKE_OBSERVE_CAPACITY,
	UKE_OBSERVE_XM_FRACTION,
	UKE_OBSERVE_XM_DEPTH,
	UKE_OBSERVE_XM_HEALTH,
	UKE_OBSERVE_XM_THERMAL_TIME,
	UKE_OBSERVE_XM_SMART_POLICY,
	UKE_OBSERVE_XM_MEAN,
	UKE_OBSERVE_XM_REMAINING,
	UKE_OBSERVE_XM_DESIGN,
	UKE_OBSERVE_XM_CHARGE,
	UKE_OBSERVE_XM_PUMP,
	UKE_OBSERVE_XM_USB_LINES,
	UKE_OBSERVE_XM_PAIRED_DESIGN,
	UKE_OBSERVE_XM_QBG,
	UKE_OBSERVE_XM_CHARGER_STATUS,
	UKE_OBSERVE_XM_NTC_PARAMETERS,
	UKE_OBSERVE_XM_CONNECTOR_STATUS,
	UKE_OBSERVE_XM_AFP_TEMPERATURE,
	UKE_OBSERVE_XM_GAUGE_MODEL,
	UKE_OBSERVE_XM_SECOND_PEAK,
	UKE_OBSERVE_XM_PORT_POLICY,
	UKE_OBSERVE_XM_PEN_HALL,
	UKE_OBSERVE_XM_PEN_TX,
	UKE_OBSERVE_FG_EXTREMA,
};

static const u32 uke_pump_fields[] = {
	UKE_XM_CP_MODE, UKE_XM_CP_PRIMARY, UKE_XM_CP_SECONDARY,
	UKE_XM_CP_PRIMARY_IBUS, UKE_XM_CP_SECONDARY_IBUS, UKE_XM_CP_VBUS,
};

static const u32 uke_fg1_fields[] = {
	UKE_XM_FG1_QMAX, UKE_XM_FG1_RM, UKE_XM_FG1_FCC, UKE_XM_FG1_RSOC,
};

static const u32 uke_fg_aging_fields[] = {
	UKE_XM_FG1_SOH, UKE_XM_FG1_FCC_SOH, UKE_XM_FG1_CYCLE,
	UKE_XM_FG1_FCC, UKE_XM_FG1_RM, UKE_XM_FG1_RSOC,
};

static const u32 uke_fg_stress_fields[] = {
	UKE_XM_FG1_CURRENT_MAX, UKE_XM_FG1_VOL_MAX, UKE_XM_FG1_TEMP_MAX,
	UKE_XM_FG1_TIME_HT, UKE_XM_FG1_TIME_OT,
};

static const u32 uke_fg_lifetime_fields[] = {
	UKE_XM_MAX_LIFE_VOL, UKE_XM_MAX_LIFE_TEMP, UKE_XM_OVER_VOL_DURATION,
};

/* These two sets of peaks can have independent gaps on the same gauge. */
static const u32 uke_fg_extrema_fields[] = {
	UKE_XM_FG1_CURRENT_MAX, UKE_XM_FG1_VOL_MAX, UKE_XM_FG1_TEMP_MAX,
	UKE_XM_FG1_TIME_HT, UKE_XM_FG1_TIME_OT,
	UKE_XM_MAX_LIFE_VOL, UKE_XM_MAX_LIFE_TEMP, UKE_XM_OVER_VOL_DURATION,
};

static const u32 uke_fraction_fields[] = {
	UKE_XM_SOC_DECIMAL, UKE_XM_SOC_DECIMAL_RATE,
};

static const u32 uke_depth_fields[] = {
	UKE_XM_DOD_COUNT, UKE_XM_DOD_COUNTLT,
};

static const u32 uke_health_fields[] = {
	UKE_XM_SOH_NEW,
};

static const u32 uke_thermal_time_fields[] = {
	UKE_XM_MAX_TEMP_OCCUR_TIME, UKE_XM_RUN_TIME,
	UKE_XM_MAX_TEMP_TIME,
};

static const u32 uke_smart_policy_fields[] = {
	UKE_XM_SMART_BATT, UKE_XM_SMART_FV,
};

static const u32 uke_mean_fields[] = {
	UKE_XM_AVERAGE_CURRENT, UKE_XM_AVERAGE_TEMPERATURE,
};

static const u32 uke_remaining_fields[] = {
	UKE_XM_GET_REMAINING_TIME,
};

static const u32 uke_design_fields[] = {
	UKE_XM_FG1_GET_DESIGN_CAPACITY,
};

static const u32 uke_charge_fields[] = {
	UKE_XM_FG1_FAST_CHARGE, UKE_XM_FG1_IMAX,
};

static const u32 uke_pump_extra_fields[] = {
	UKE_XM_BQ2597X_BUS_DELTA, UKE_XM_BQ2597X_BATTERY_PRESENT,
	UKE_XM_BQ2597X_SLAVE_BATTERY_PRESENT, UKE_XM_BQ2597X_BATTERY_VOLTAGE,
};

static const u32 uke_usb_lines_fields[] = {
	UKE_XM_LPD_SBU1, UKE_XM_LPD_SBU2,
	UKE_XM_LPD_CC1, UKE_XM_LPD_CC2,
	UKE_XM_LPD_DP, UKE_XM_LPD_DM,
};

static const u32 uke_paired_design_fields[] = {
	UKE_XM_FG1_VOL, UKE_XM_FG2_VOL,
	UKE_XM_FG1_GET_DESIGN_CAPACITY, UKE_XM_FG2_GET_DESIGN_CAPACITY,
	UKE_XM_FG1_SOC, UKE_XM_FG2_SOC,
	UKE_XM_FG2_QMAX,
};

static const u32 uke_qbg_fields[] = {
	UKE_XM_QBG_CURR,
};
static const u32 uke_charger_status_fields[] = {
	UKE_XM_CHIP_OK,
	UKE_XM_THERMAL_SCENE,
	UKE_XM_CHARGER_USER_VALUE_MAP,
};

static const u32 uke_ntc_parameters_fields[] = {
	UKE_XM_TWO_NTC_PARAMETER1,
	UKE_XM_TWO_NTC_PARAMETER2,
	UKE_XM_TWO_NTC_PARAMETER3,
	UKE_XM_TWO_NTC_PARAMETER4,
	UKE_XM_TWO_NTC_PARAMETER5,
	UKE_XM_TWO_NTC_PARAMETER6,
};

static const u32 uke_connector_status_fields[] = {
	UKE_XM_USBINTERFACE,
	UKE_XM_CID_STATUS,
	UKE_XM_HAS_DP,
	UKE_XM_LPD_CONTROL,
	UKE_XM_CALC_RVALUE,
};

static const u32 uke_afp_temperature_fields[] = {
	UKE_XM_AFP_TEMP,
};

static const u32 uke_gauge_model_fields[] = {
	UKE_XM_FG1_TSIM,
	UKE_XM_FG1_TAMBIENT,
	UKE_XM_FG1_TREMQ,
	UKE_XM_FG1_TFULLQ,
	UKE_XM_FG1_AI,
};

static const u32 uke_second_peak_fields[] = {
	UKE_XM_FG2_TEMP_MAX,
};

/* Firmware-reported policy only. No CC toggle or protection writes. */
static const u32 uke_port_policy_fields[] = {
	UKE_XM_TYPEC_MODE, UKE_XM_THERMAL_REMOVE,
	UKE_XM_CC_TOGGLE, UKE_XM_OPEN_LOADSW,
};

static const u32 uke_pen_hall_fields[] = {
	UKE_XM_PEN_HALL3,
	UKE_XM_PEN_HALL4,
	UKE_XM_PEN_HALL3_S,
	UKE_XM_PEN_HALL4_S,
	UKE_XM_PEN_PPE_HALL_N,
	UKE_XM_PEN_PPE_HALL_S,
};

static const u32 uke_pen_tx_fields[] = {
	UKE_XM_TX_IOUT,
	UKE_XM_TX_VOUT,
	UKE_XM_PEN_SOC,
	UKE_XM_PEN_TX_SS,
	UKE_XM_PEN_PLACE_ERR,
};

/* Read both dual-only selectors first. Single-gauge SOH and FCC may alias. */
static const u32 uke_dual_aging_fields[] = {
	UKE_XM_FG1_VOL, UKE_XM_FG2_VOL, UKE_XM_FG1_FCC, UKE_XM_FG2_FCC,
	UKE_XM_FG1_SOH, UKE_XM_FG2_SOH, UKE_XM_FG1_CYCLE, UKE_XM_FG2_CYCLE,
};

static const u32 uke_dual_state_fields[] = {
	UKE_XM_FG1_VOL, UKE_XM_FG2_VOL, UKE_XM_FG1_RM, UKE_XM_FG2_RM,
	UKE_XM_FG1_RSOC, UKE_XM_FG2_RSOC, UKE_XM_FG1_TEMP, UKE_XM_FG2_TEMP,
	UKE_XM_FG1_IBATT, UKE_XM_FG2_IBATT,
};

/* Keep the two voltage and two current requests adjacent for load steps. */
enum uke_pair_index {
	PAIR_V, PAIR_I = 2, PAIR_T = 4, PAIR_RM = 6, PAIR_SOC = 8,
	PAIR_FCC = 10, PAIR_SOH = 12, PAIR_CYCLES = 14,
};

static const u32 uke_pair_fields[] = {
	[PAIR_V] = UKE_XM_FG1_VOL, UKE_XM_FG2_VOL,
	[PAIR_I] = UKE_XM_FG1_IBATT, UKE_XM_FG2_IBATT,
	[PAIR_T] = UKE_XM_FG1_TEMP, UKE_XM_FG2_TEMP,
	[PAIR_RM] = UKE_XM_FG1_RM, UKE_XM_FG2_RM,
	[PAIR_SOC] = UKE_XM_FG1_RSOC, UKE_XM_FG2_RSOC,
	[PAIR_FCC] = UKE_XM_FG1_FCC, UKE_XM_FG2_FCC,
	[PAIR_SOH] = UKE_XM_FG1_SOH, UKE_XM_FG2_SOH,
	[PAIR_CYCLES] = UKE_XM_FG1_CYCLE, UKE_XM_FG2_CYCLE,
};

static const u32 uke_capacity_fields[] = {
	BATT_CHG_FULL, BATT_CHG_FULL_DESIGN,
};

static const u32 uke_pen_dock_fields[] = {
	UKE_XM_PEN_SOC, UKE_XM_PEN_TX_SS, UKE_XM_PEN_PLACE_ERR,
};

static const u32 uke_shutdown_delay_fields[] = {
	UKE_XM_SHUTDOWN_DELAY,
};

#define UKE_SNAPSHOT_MAX	16
#define UKE_SNAPSHOT(_fields, ...) {						\
	.fields = _fields,							\
	.count = ARRAY_SIZE(_fields) +						\
		 BUILD_BUG_ON_ZERO(ARRAY_SIZE(_fields) > UKE_SNAPSHOT_MAX),	\
	__VA_ARGS__								\
}

static const struct {
	const u32 *fields;
	unsigned int count;
	bool gauge;
	bool dual;
	bool global;
	bool pen;
} uke_snapshots[] = {
	[UKE_OBSERVE_PUMPS] = UKE_SNAPSHOT(uke_pump_fields),
	[UKE_OBSERVE_FG1] = UKE_SNAPSHOT(uke_fg1_fields),
	[UKE_OBSERVE_PEN_DOCK] = UKE_SNAPSHOT(uke_pen_dock_fields),
	[UKE_OBSERVE_SHUTDOWN_DELAY] = UKE_SNAPSHOT(uke_shutdown_delay_fields),
	[UKE_OBSERVE_FG_AGING] = UKE_SNAPSHOT(uke_fg_aging_fields, .gauge = true),
	[UKE_OBSERVE_FG_STRESS] = UKE_SNAPSHOT(uke_fg_stress_fields, .gauge = true),
	[UKE_OBSERVE_FG_LIFETIME] = UKE_SNAPSHOT(uke_fg_lifetime_fields, .gauge = true),
	[UKE_OBSERVE_FG_EXTREMA] =
		UKE_SNAPSHOT(uke_fg_extrema_fields, .gauge = true, .global = true),
	[UKE_OBSERVE_DUAL_AGING] = UKE_SNAPSHOT(uke_dual_aging_fields, .gauge = true, .dual = true),
	[UKE_OBSERVE_DUAL_STATE] = UKE_SNAPSHOT(uke_dual_state_fields, .gauge = true, .dual = true),
	[UKE_OBSERVE_PAIR] = UKE_SNAPSHOT(uke_pair_fields, .gauge = true, .dual = true),
	[UKE_OBSERVE_CAPACITY] = UKE_SNAPSHOT(uke_capacity_fields, .gauge = true),
	[UKE_OBSERVE_XM_FRACTION] =
		UKE_SNAPSHOT(uke_fraction_fields, .gauge = true, .global = true),
	[UKE_OBSERVE_XM_DEPTH] =
		UKE_SNAPSHOT(uke_depth_fields, .gauge = true, .global = true),
	[UKE_OBSERVE_XM_HEALTH] =
		UKE_SNAPSHOT(uke_health_fields, .gauge = true, .global = true),
	[UKE_OBSERVE_XM_THERMAL_TIME] =
		UKE_SNAPSHOT(uke_thermal_time_fields, .gauge = true, .global = true),
	[UKE_OBSERVE_XM_SMART_POLICY] =
		UKE_SNAPSHOT(uke_smart_policy_fields, .gauge = true, .global = true),
	[UKE_OBSERVE_XM_MEAN] =
		UKE_SNAPSHOT(uke_mean_fields, .gauge = true, .global = true),
	[UKE_OBSERVE_XM_REMAINING] =
		UKE_SNAPSHOT(uke_remaining_fields, .gauge = true, .global = true),
	[UKE_OBSERVE_XM_DESIGN] =
		UKE_SNAPSHOT(uke_design_fields, .gauge = true, .global = true),
	[UKE_OBSERVE_XM_CHARGE] =
		UKE_SNAPSHOT(uke_charge_fields, .gauge = true, .global = true),
	[UKE_OBSERVE_XM_PUMP] =
		UKE_SNAPSHOT(uke_pump_extra_fields, .gauge = true, .global = true),
	[UKE_OBSERVE_XM_USB_LINES] =
		UKE_SNAPSHOT(uke_usb_lines_fields, .gauge = true, .global = true),
	[UKE_OBSERVE_XM_PAIRED_DESIGN] =
		UKE_SNAPSHOT(uke_paired_design_fields, .gauge = true, .global = true, .dual = true),
	[UKE_OBSERVE_XM_QBG] =
		UKE_SNAPSHOT(uke_qbg_fields, .gauge = true, .global = true),
	[UKE_OBSERVE_XM_CHARGER_STATUS] =
		UKE_SNAPSHOT(uke_charger_status_fields, .gauge = true, .global = true),
	[UKE_OBSERVE_XM_NTC_PARAMETERS] =
		UKE_SNAPSHOT(uke_ntc_parameters_fields, .gauge = true, .global = true),
	[UKE_OBSERVE_XM_CONNECTOR_STATUS] =
		UKE_SNAPSHOT(uke_connector_status_fields, .gauge = true, .global = true),
	[UKE_OBSERVE_XM_AFP_TEMPERATURE] =
		UKE_SNAPSHOT(uke_afp_temperature_fields, .gauge = true, .global = true),
	[UKE_OBSERVE_XM_GAUGE_MODEL] =
		UKE_SNAPSHOT(uke_gauge_model_fields, .gauge = true, .global = true),
	[UKE_OBSERVE_XM_SECOND_PEAK] =
		UKE_SNAPSHOT(uke_second_peak_fields, .gauge = true, .global = true, .dual = true),
	[UKE_OBSERVE_XM_PORT_POLICY] =
		UKE_SNAPSHOT(uke_port_policy_fields, .gauge = true, .global = true),
	[UKE_OBSERVE_XM_PEN_HALL] =
		UKE_SNAPSHOT(uke_pen_hall_fields, .gauge = true, .global = true, .pen = true),
	[UKE_OBSERVE_XM_PEN_TX] =
		UKE_SNAPSHOT(uke_pen_tx_fields, .gauge = true, .global = true, .pen = true),
};

static bool uke_snapshot_kind(enum qcom_battmgr_uke_observation_kind kind)
{
	return (unsigned int)kind < ARRAY_SIZE(uke_snapshots) && uke_snapshots[kind].count;
}

static bool uke_snapshot_enabled(enum qcom_battmgr_uke_observation_kind kind)
{
	if (!uke_snapshot_kind(kind))
		return false;
	if (uke_snapshots[kind].pen)
		return READ_ONCE(uke_focus_pen_304_observe);
	if (uke_snapshots[kind].dual)
		return READ_ONCE(uke_dual_gauge_304_observe);
	return kind != UKE_OBSERVE_PEN_DOCK || READ_ONCE(uke_focus_pen_304_observe);
}

static int qcom_battmgr_uke_battery_property(int property, bool to_wire);

static u32 uke_snapshot_wire(enum qcom_battmgr_uke_observation_kind kind, u32 field)
{
	return kind == UKE_OBSERVE_CAPACITY ?
		qcom_battmgr_uke_battery_property(field, true) : field;
}

static bool uke_snapshot_valid(enum qcom_battmgr_uke_observation_kind kind,
			       u32 opcode, u32 property)
{
	unsigned int i;

	if (!uke_snapshot_enabled(kind) ||
	    opcode != (kind == UKE_OBSERVE_CAPACITY ? BATTMGR_BAT_PROPERTY_GET :
						       UKE_INPUT_SUSPEND_GET))
		return false;
	for (i = 0; i < uke_snapshots[kind].count; i++)
		if (uke_snapshot_wire(kind, uke_snapshots[kind].fields[i]) == property)
			return true;
	return false;
}

struct qcom_battmgr_uke_observation {
	enum qcom_battmgr_uke_observation_kind kind;
	enum qcom_battmgr_uke_mifc_step mifc_step;
	enum qcom_battmgr_uke_mifc_scalar_step scalar_step;
	struct qcom_battmgr_uke_mifc_payload *mifc_reply;
	bool mifc_online;
	u64 instance;
	u32 generation;
	u32 firmware;
	u32 source;
	u32 settings;
	unsigned long deadline;
};

#define UKE_HISTORY_SIZE 16

struct uke_imbalance {
	u64 end;
	s32 uv, temp, rm, fcc, soc, soh;
	u32 ambiguous;
};

/* Only successful full reads update this history, under battmgr->lock. */
struct uke_pair_log {
	struct qcom_battmgr_uke_observation epoch;
	u64 boot, duration;
	u32 last[UKE_SNAPSHOT_MAX];
	struct uke_imbalance entries[UKE_HISTORY_SIZE];
	unsigned int head, count;
};

struct qcom_battmgr_uke_current_band {
	s32 min_temperature, max_temperature;
	u32 current_max_ua, voltage_max_uv;
};

struct qcom_battmgr_uke_settings {
	u64 instance, received_ns;
	u32 generation, firmware, source, settings_generation;
	u32 enabled, start, end;
};

struct qcom_battmgr_uke_event_power {
	u64 epoch;
	u64 started_ns;
	u32 voltage_uv;
	s32 current_ua;
	bool complete;
};

struct qcom_battmgr {
	struct device *dev;
	struct pmic_glink_client *client;

	enum qcom_battmgr_variant variant;

	struct power_supply *ac_psy;
	struct power_supply *bat_psy;
	struct power_supply *usb_psy;
	struct power_supply *wls_psy;

	enum qcom_battmgr_unit unit;

	int error;
	struct completion ack;
	struct notifier_block shutdown_nb;
	wait_queue_head_t initial_service_wait;
	unsigned long initial_service_deadline;
	bool initial_service_done;
	struct work_struct publish_battery_work;
	struct delayed_work battery_status_work;
	struct work_struct protection_event_work;
	/* Protected by transaction.lock. */
	u64 battery_status_deadline;
	bool battery_status_pending;

	bool service_up;
	struct qcom_battmgr_uke_transaction transaction;
	struct uke_pair_log *pair_log;
	/* Observational only; access under lock and transaction.lock. */
	struct qcom_battmgr_uke_settings settings_observation;
	struct qcom_battmgr_uke_event_power event_power;
	/* Protected by lock; transaction epochs are checked under its spinlock. */
	struct {
		struct pid *owner;
		u64 expires_ns, instance_ns, verified_ns, verified_until_ns;
		u64 reviewed_ns, invalidation_ns, settings_probe_ns;
		u64 settings_change_probe_ns;
		u32 firmware_generation, source_generation, ack_bytes, usb_type;
		u32 verified_generation, verified_firmware, verified_source;
		u32 readback_generation;
		u32 voltage_min_uv, voltage_max_uv, current_abs_max_ua;
		u32 fallback_start;
		int temperature_min, temperature_max, last_error;
		int external_min[3], external_max[3];
		bool moisture_enabling, moisture_uncertain;
		bool safety_request;
		u32 input_suspended;
		u32 moisture_generation;
		bool may_enable, standard_clients, enabled, verified;
		char evidence[65];
		/* One synchronous, fixed enable-only operation; never a general lease. */
		bool preconfigured_enable, preconfigured_uncertain;
		bool preconfigured_apply, preconfigured_limit_attempted;
		u32 preconfigured_generation, preconfigured_settings_generation;
		bool current_admitted, current_verified;
		u32 current_min_ua, current_max_ua, source_budget_ua, current_ua;
		u32 current_read_generation, current_generation, current_firmware, current_source;
		u64 current_verified_ns, current_until_ns, measurement_ns;
		u32 measurement_generation, measured_voltage, band_count;
		s32 measured_temperature, measured_current;
		struct qcom_battmgr_uke_current_band bands[8];
	} control;
	struct {
		u64 began_ns;
		u32 generation, firmware, source, settings;
		u32 start, end;
		bool armed, uncertain;
	} manual_pair;
	struct {
		struct qcom_battmgr_uke_settings before;
		u64 began_ns;
		bool enabled;
		bool armed;
		bool uncertain;
	} night_charging;
	struct {
		u64 received_ns, dry_since_ns, dry_last_ns, inhibit_readback_ns;
		u32 generation, firmware, source, enabled, moisture, dry_samples, faults;
		bool wet_latched, inhibit_owned, inhibit_verified, inhibit_uncertain;
	} protection;

	struct qcom_battmgr_info info;
	struct qcom_battmgr_status status;
	struct qcom_battmgr_ac ac;
	struct qcom_battmgr_usb usb;
	struct qcom_battmgr_wireless wireless;

	struct work_struct enable_work;
	struct notifier_block charge_screen_nb;
	struct uke_o82_charge_screen_event charge_screen;
	bool charge_screen_registered;

	/*
	 * @lock is used to prevent concurrent power supply requests to the
	 * firmware, as it then stops responding.
	 */
	struct mutex lock;
};

static void qcom_battmgr_sm8350_callback(struct qcom_battmgr *battmgr,
				       const struct qcom_battmgr_message *resp, size_t len);

static bool qcom_battmgr_uke_control_live(struct qcom_battmgr *battmgr, bool owner)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;

	return IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_THRESHOLDS) &&
		battmgr->variant == QCOM_BATTMGR_UKE && battmgr->control.owner &&
		(!owner || task_tgid(current) == battmgr->control.owner ||
		 (battmgr->control.standard_clients && uid_eq(current_euid(), GLOBAL_ROOT_UID))) &&
		ktime_get_boottime_ns() < battmgr->control.expires_ns &&
		battmgr->control.reviewed_ns > battmgr->control.invalidation_ns &&
		battmgr->control.instance_ns == tx->instance_ns &&
		battmgr->control.firmware_generation == tx->firmware_generation &&
		battmgr->control.source_generation == tx->source_generation &&
		battmgr->service_up && !tx->desynced && !tx->suspended && !tx->removing;
}

static int qcom_battmgr_uke_standard_threshold(struct qcom_battmgr *battmgr,
					      int value, bool start);

static u32 qcom_battmgr_uke_generation(struct qcom_battmgr *battmgr)
{
	unsigned long flags;
	u32 generation;

	spin_lock_irqsave(&battmgr->transaction.lock, flags);
	generation = battmgr->transaction.generation;
	spin_unlock_irqrestore(&battmgr->transaction.lock, flags);
	return generation;
}

static bool qcom_battmgr_uke_oem_status_property(u32 property,
			const struct qcom_battmgr_uke_observation *obs)
{
	if (!IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_OEM_STATUS))
		return false;

	if (obs && uke_snapshot_kind(obs->kind) && uke_snapshots[obs->kind].gauge)
		return uke_snapshot_valid(obs->kind, UKE_INPUT_SUSPEND_GET, property);

	switch (property) {
	case UKE_XM_SHUTDOWN_DELAY:
		return obs && obs->kind == UKE_OBSERVE_SHUTDOWN_DELAY;
	case UKE_XM_PEN_SOC:
	case UKE_XM_PEN_TX_SS:
	case UKE_XM_PEN_PLACE_ERR:
		return obs && obs->kind == UKE_OBSERVE_PEN_DOCK &&
		       READ_ONCE(uke_focus_pen_304_observe);
	case UKE_XM_REAL_TYPE:
	case UKE_XM_CONNECTOR_TEMP:
	case UKE_XM_CONNECTOR_TEMP2:
	case UKE_XM_PACK_AUTHENTIC:
	case UKE_XM_BATTERY_ADAPTER_MATCH:
	case UKE_XM_NTC_ALARM:
	case UKE_XM_PD_VERIFY_PROCESS:
	case UKE_XM_PD_CURRENT_STATE:
	case UKE_XM_PD_PDO2:
	case UKE_XM_PD_VERIFIED:
	case UKE_XM_UVDM_STATE:
	case UKE_XM_CP_MODE:
	case UKE_XM_CP_PRIMARY:
	case UKE_XM_CP_SECONDARY:
	case UKE_XM_CP_PRIMARY_IBUS:
	case UKE_XM_CP_SECONDARY_IBUS:
	case UKE_XM_CP_VBUS:
	case UKE_XM_CC_ORIENTATION:
	case UKE_XM_POWER_CLASS:
	case UKE_XM_CC_SHORT_VBUS:
	case UKE_XM_ADAPTER_ID:
	case UKE_XM_ADAPTER_SVID:
	case UKE_XM_NIGHT_CHARGING:
	case UKE_XM_FAST_CHARGE_MODE:
	case UKE_XM_APDO_MAX:
	case UKE_XM_SPORT_MODE:
	case UKE_XM_SMART_CHG:
	case UKE_XM_SMART_SIC_MODE:
	case UKE_XM_FG1_QMAX:
	case UKE_XM_FG1_RM:
	case UKE_XM_FG1_FCC:
	case UKE_XM_FG1_RSOC:
	case UKE_XM_HANDLE_STATE:
	case UKE_XM_HANDLE_STOP_CHARGING:
		return true;
	default:
		return false;
	}
}

/* Called with the transaction lock held immediately before sending. */
static bool qcom_battmgr_uke_manual_pair_matches(struct qcom_battmgr *battmgr,
					const struct qcom_battmgr_charge_ctrl_request *msg)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	u64 now = ktime_get_boottime_ns();
	u32 delta = battmgr->manual_pair.end - battmgr->manual_pair.start;

	return battmgr->manual_pair.armed &&
		battmgr->manual_pair.generation == tx->generation &&
		battmgr->manual_pair.firmware == tx->firmware_generation &&
		battmgr->manual_pair.source == tx->source_generation &&
		battmgr->manual_pair.settings == tx->settings_generation &&
		now >= battmgr->manual_pair.began_ns &&
		now - battmgr->manual_pair.began_ns <= 5ULL * NSEC_PER_SEC &&
		!battmgr->protection.wet_latched && !battmgr->protection.faults &&
		le32_to_cpu(msg->hdr.owner) == PMIC_GLINK_OWNER_BATTMGR &&
		le32_to_cpu(msg->hdr.type) == PMIC_GLINK_REQ_RESP &&
		le32_to_cpu(msg->enable) == 1 &&
		le32_to_cpu(msg->target_soc) == battmgr->manual_pair.end &&
		le32_to_cpu(msg->delta_soc) == delta;
}

static bool qcom_battmgr_uke_night_context_valid(struct qcom_battmgr *battmgr)
{
	const struct qcom_battmgr_uke_settings *before = &battmgr->night_charging.before;
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	u64 now = ktime_get_boottime_ns();

	lockdep_assert_held(&tx->lock);
	return battmgr->service_up && !tx->suspended && !tx->removing && !tx->desynced &&
		before->instance == tx->instance_ns && before->generation == tx->generation &&
		before->firmware == tx->firmware_generation &&
		before->source == tx->source_generation &&
		before->settings_generation == tx->settings_generation &&
		now >= battmgr->night_charging.began_ns &&
		now - battmgr->night_charging.began_ns <= 5ULL * NSEC_PER_SEC &&
		!battmgr->protection.wet_latched && !battmgr->protection.faults &&
		!qcom_battmgr_uke_control_live(battmgr, false);
}

static bool qcom_battmgr_uke_can_publish(struct qcom_battmgr *battmgr, u32 generation);

static struct qcom_battmgr_uke_observation
qcom_battmgr_uke_observation_begin(struct qcom_battmgr *battmgr,
				  enum qcom_battmgr_uke_observation_kind kind)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	struct qcom_battmgr_uke_observation obs;
	unsigned long flags;

	lockdep_assert_held(&battmgr->lock);
	spin_lock_irqsave(&tx->lock, flags);
	obs = (struct qcom_battmgr_uke_observation) {
		.kind = kind,
		.instance = tx->instance_ns,
		.generation = tx->generation,
		.firmware = tx->firmware_generation,
		.source = tx->source_generation,
		.settings = tx->settings_generation,
		.deadline = jiffies + 2 * HZ,
	};
	spin_unlock_irqrestore(&tx->lock, flags);
	return obs;
}

static int qcom_battmgr_uke_observation_check(struct qcom_battmgr *battmgr,
					     const struct qcom_battmgr_uke_observation *obs)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;

	if (!qcom_battmgr_uke_can_publish(battmgr, obs->generation) ||
	    obs->instance != tx->instance_ns ||
	    obs->firmware != tx->firmware_generation ||
	    obs->source != tx->source_generation ||
	    obs->settings != tx->settings_generation)
		return -EAGAIN;
	if (time_after_eq(jiffies, obs->deadline))
		return -ETIMEDOUT;
	if (uke_snapshot_kind(obs->kind) && fatal_signal_pending(current))
		return -EINTR;
	if (uke_snapshot_kind(obs->kind) && uke_snapshots[obs->kind].gauge &&
	    tx->mifc_uncertain)
		return -EPIPE;
	if (obs->kind == UKE_OBSERVE_MIFC_WIDE || obs->kind == UKE_OBSERVE_MIFC_SCALAR) {
		if (fatal_signal_pending(current))
			return -EINTR;
		if (tx->mifc_uncertain)
			return -EPIPE;
		if (!obs->mifc_online)
			return -ENOLINK;
		if (battmgr->protection.wet_latched || battmgr->protection.faults)
			return -EACCES;
	}
	return 0;
}

struct qcom_battmgr_uke_observation_send {
	struct qcom_battmgr *battmgr;
	const struct qcom_battmgr_uke_observation *observation;
};

static int qcom_battmgr_uke_observation_validate_send(void *context)
{
	struct qcom_battmgr_uke_observation_send *send = context;

	return qcom_battmgr_uke_observation_check(send->battmgr, send->observation);
}

static void qcom_battmgr_uke_observation_queued(void *context)
{
	struct qcom_battmgr_uke_observation_send *send = context;
	struct qcom_battmgr_uke_transaction *tx = &send->battmgr->transaction;

	lockdep_assert_held(&tx->lock);
	tx->pending = true;
}

static bool
qcom_battmgr_uke_observation_request_valid(const struct qcom_battmgr_property_request *request,
					  size_t len,
					  enum qcom_battmgr_uke_observation_kind kind)
{
	u32 opcode, property;

	if (!IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_OEM_STATUS) ||
	    len != sizeof(*request) ||
	    le32_to_cpu(request->hdr.owner) != PMIC_GLINK_OWNER_BATTMGR ||
	    le32_to_cpu(request->hdr.type) != PMIC_GLINK_REQ_RESP ||
	    request->battery || request->value)
		return false;

	opcode = le32_to_cpu(request->hdr.opcode);
	property = le32_to_cpu(request->property);
	if (uke_snapshot_kind(kind))
		return uke_snapshot_valid(kind, opcode, property);
	if (kind == UKE_OBSERVE_WIRED_RECHARGE) {
		switch (opcode) {
		case BATTMGR_USB_PROPERTY_GET:
			return property == USB_ONLINE || property == UKE_USB_REAL_TYPE;
		case BATTMGR_BAT_PROPERTY_GET:
			return property == BATT_STATUS || property == BATT_HEALTH;
		case BATTMGR_WLS_PROPERTY_GET:
			return property == WLS_ONLINE;
		case UKE_INPUT_SUSPEND_GET:
			return property == UKE_XM_PACK_AUTHENTIC ||
			       property == UKE_XM_BATTERY_ADAPTER_MATCH ||
			       property == UKE_XM_CONNECTOR_TEMP;
		default:
			return false;
		}
	}

	if (kind != UKE_OBSERVE_MIFC)
		return false;
	if (opcode == BATTMGR_USB_PROPERTY_GET)
		return property == USB_ONLINE;
	if (opcode != UKE_INPUT_SUSPEND_GET)
		return false;

	switch (property) {
	case UKE_XM_PACK_AUTHENTIC:
	case UKE_XM_REAL_TYPE:
	case UKE_XM_PD_PDO2:
	case UKE_XM_PD_CURRENT_STATE:
	case UKE_XM_UVDM_STATE:
	case UKE_XM_ADAPTER_SVID:
	case UKE_XM_ADAPTER_ID:
	case UKE_XM_PD_VERIFY_PROCESS:
	case UKE_XM_PD_VERIFIED:
		return true;
	default:
		return false;
	}
}

static bool
qcom_battmgr_uke_mifc_wire_valid(const struct qcom_battmgr_uke_mifc_message *request,
				 size_t len, const struct qcom_battmgr_uke_observation *obs)
{
	u32 opcode, property;

	if (len != sizeof(*request) ||
	    le32_to_cpu(request->hdr.owner) != PMIC_GLINK_OWNER_BATTMGR ||
	    le32_to_cpu(request->hdr.type) != PMIC_GLINK_REQ_RESP)
		return false;

	opcode = le32_to_cpu(request->hdr.opcode);
	property = le32_to_cpu(request->property);
	switch (obs->mifc_step) {
	case UKE_MIFC_NO_STEP:
		return false;
	case UKE_MIFC_WRITE_SEED:
		return opcode == UKE_INPUT_SUSPEND_SET && property == UKE_XM_MIFC_SEED &&
		       !obs->mifc_reply;
	case UKE_MIFC_WRITE_CHALLENGE:
		return opcode == UKE_INPUT_SUSPEND_SET &&
		       property == UKE_XM_MIFC_AUTHENTICATION && !obs->mifc_reply;
	case UKE_MIFC_READ_REPLY:
		return opcode == UKE_INPUT_SUSPEND_GET &&
		       property == UKE_XM_MIFC_AUTHENTICATION && obs->mifc_reply &&
		       !memchr_inv(request->payload.data, 0, sizeof(request->payload.data));
	}
	return false;
}

static void
qcom_battmgr_uke_mifc_swap_words(struct qcom_battmgr_uke_mifc_payload *out,
				 const struct qcom_battmgr_uke_mifc_payload *wire)
{
	unsigned int i;

	/* The OEM file ABI reverses the four bytes within each 32-bit word. */
	for (i = 0; i < sizeof(out->data); i++)
		out->data[i] = wire->data[i ^ 3];
}

static u32 qcom_battmgr_uke_mifc_query_property(enum qcom_battmgr_uke_mifc_scalar_step step)
{
	switch (step) {
	case UKE_MIFC_QUERY_VERSION:
		return UKE_XM_MIFC_VERSION;
	case UKE_MIFC_QUERY_VOLTAGE:
		return UKE_XM_MIFC_VOLTAGE;
	case UKE_MIFC_QUERY_TEMPERATURE:
		return UKE_XM_MIFC_TEMPERATURE;
	default:
		return 0;
	}
}

static bool
qcom_battmgr_uke_mifc_scalar_valid(const struct qcom_battmgr_property_request *request,
				   size_t len, const struct qcom_battmgr_uke_observation *obs)
{
	u32 opcode, property, value, query;

	if (len != sizeof(*request) || request->battery ||
	    le32_to_cpu(request->hdr.owner) != PMIC_GLINK_OWNER_BATTMGR ||
	    le32_to_cpu(request->hdr.type) != PMIC_GLINK_REQ_RESP)
		return false;

	opcode = le32_to_cpu(request->hdr.opcode);
	property = le32_to_cpu(request->property);
	value = le32_to_cpu(request->value);
	query = qcom_battmgr_uke_mifc_query_property(obs->scalar_step);
	if (query)
		return (opcode == UKE_INPUT_SUSPEND_GET || opcode == UKE_INPUT_SUSPEND_SET) &&
		       property == query && !value;
	if (opcode != UKE_INPUT_SUSPEND_SET)
		return false;

	switch (obs->scalar_step) {
	case UKE_MIFC_VERIFY_START:
		return property == UKE_XM_PD_VERIFY_PROCESS && value == 1;
	case UKE_MIFC_REJECT_PEER:
		return property == UKE_XM_MIFC_PEER_RESULT && !value;
	case UKE_MIFC_ACCEPT_PEER:
		return property == UKE_XM_MIFC_PEER_RESULT && value == 1;
	case UKE_MIFC_VERIFY_STOP:
		return property == UKE_XM_PD_VERIFY_PROCESS && !value;
	default:
		return false;
	}
}

static int qcom_battmgr_uke_request(struct qcom_battmgr *battmgr, void *data, size_t len,
				    bool observe_fcc,
				    const struct qcom_battmgr_uke_observation *obs)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	const struct qcom_battmgr_property_request *request = data;
	const struct qcom_battmgr_charge_ctrl_request *limit = data;
	const struct qcom_battmgr_uke_mifc_message *wide_request = data;
	const struct pmic_glink_hdr *hdr = data;
	unsigned long flags, left, now;
	u32 generation, opcode = le32_to_cpu(hdr->opcode);
	bool shutdown = opcode == BATTMGR_SHUTDOWN_REQUEST;
	bool wide = obs && obs->kind == UKE_OBSERVE_MIFC_WIDE;
	bool scalar = obs && obs->kind == UKE_OBSERVE_MIFC_SCALAR;
	bool authentication = wide || scalar;
	bool guarded = authentication || (obs && (obs->kind == UKE_OBSERVE_MIFC ||
						     uke_snapshot_kind(obs->kind)));
	bool unsent = false;
	bool admitted_one_shot, oem_status = false, timed_out = false, night_set = false;
	bool quarantined;
	int ret, send_ret;

	lockdep_assert_held(&battmgr->lock);
	if (wide && obs->mifc_reply)
		memset(obs->mifc_reply, 0, sizeof(*obs->mifc_reply));

	spin_lock_irqsave(&tx->lock, flags);
	if (tx->removing)
		ret = -ENODEV;
	else if (tx->suspended)
		ret = -EHOSTDOWN;
	else if (tx->desynced)
		ret = -EPIPE;
	else if (!battmgr->service_up)
		ret = -EAGAIN;
	else
		ret = 0;
	if (ret)
		goto out_unlock;

	if (authentication) {
		if (observe_fcc || battmgr->variant != QCOM_BATTMGR_UKE ||
		    !IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_OEM_STATUS) ||
		    (wide ? !qcom_battmgr_uke_mifc_wire_valid(wide_request, len, obs) :
			    !qcom_battmgr_uke_mifc_scalar_valid(request, len, obs))) {
			ret = -EACCES;
			goto out_unlock;
		}
		goto reserve;
	}

	if (obs && (observe_fcc ||
		    !qcom_battmgr_uke_observation_request_valid(request, len, obs->kind))) {
		ret = -EACCES;
		goto out_unlock;
	}

	if (observe_fcc) {
		if (!IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_OEM_STATUS) ||
		    battmgr->variant != QCOM_BATTMGR_UKE || len != sizeof(*request) ||
		    opcode != BATTMGR_BAT_PROPERTY_GET ||
		    le32_to_cpu(hdr->owner) != PMIC_GLINK_OWNER_BATTMGR ||
		    le32_to_cpu(hdr->type) != PMIC_GLINK_REQ_RESP ||
		    le32_to_cpu(request->property) != UKE_BATT_FCC_WIRE ||
		    request->battery || request->value) {
			ret = -EACCES;
			goto out_unlock;
		}
		/* Keep the raw result out of the admitted current setting. */
		oem_status = true;
	}
	if (opcode == BATTMGR_USB_PROPERTY_SET && len == sizeof(*request) &&
	    le32_to_cpu(request->property) == USB_INPUT_CURR_LIMIT &&
	    le32_to_cpu(request->value) &&
	    (battmgr->protection.wet_latched || battmgr->protection.faults)) {
		ret = -EACCES;
		goto out_unlock;
	}
	if (opcode == UKE_INPUT_SUSPEND_GET || opcode == UKE_INPUT_SUSPEND_SET) {
		u32 property;

		if (len != sizeof(*request) ||
		    le32_to_cpu(hdr->owner) != PMIC_GLINK_OWNER_BATTMGR ||
		    le32_to_cpu(hdr->type) != PMIC_GLINK_REQ_RESP) {
			ret = -EACCES;
			goto out_unlock;
		}
		property = le32_to_cpu(request->property);
		oem_status = opcode == UKE_INPUT_SUSPEND_GET &&
			     qcom_battmgr_uke_oem_status_property(property, obs);
		if (opcode == UKE_INPUT_SUSPEND_SET && property == UKE_XM_NIGHT_CHARGING) {
			if (!battmgr->night_charging.armed || request->battery ||
			    le32_to_cpu(request->value) != battmgr->night_charging.enabled ||
			    !qcom_battmgr_uke_night_context_valid(battmgr)) {
				ret = -EACCES;
				goto out_unlock;
			}
			night_set = true;
		} else if (oem_status) {
			if (request->battery || request->value) {
				ret = -EACCES;
				goto out_unlock;
			}
		} else if (property != UKE_INPUT_SUSPEND_PROPERTY ||
			   (opcode == UKE_INPUT_SUSPEND_SET && le32_to_cpu(request->value) > 1) ||
			   (opcode == UKE_INPUT_SUSPEND_SET && !request->value &&
			    battmgr->protection.generation != tx->generation) ||
			   !battmgr->control.safety_request ||
			   !qcom_battmgr_uke_control_live(battmgr, true)) {
			ret = -EACCES;
			goto out_unlock;
		}
	}
	/* Only the reviewed enable-only protection operation may use USB wire 8. */
	if (opcode == BATTMGR_USB_PROPERTY_SET && len == sizeof(*request) &&
	    le32_to_cpu(request->property) != USB_INPUT_CURR_LIMIT &&
	    !(le32_to_cpu(request->property) == USB_MOISTURE_EN &&
	      le32_to_cpu(hdr->owner) == PMIC_GLINK_OWNER_BATTMGR &&
	      le32_to_cpu(hdr->type) == PMIC_GLINK_REQ_RESP &&
	      le32_to_cpu(request->value) == 1 && battmgr->control.moisture_enabling &&
	      battmgr->control.moisture_generation == tx->generation &&
	      qcom_battmgr_uke_control_live(battmgr, true))) {
		ret = -EACCES;
		goto out_unlock;
	}
	if (opcode == BATTMGR_CHG_CTRL_LIMIT_EN || opcode == BATTMGR_BAT_PROPERTY_SET) {
		if (!IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_THRESHOLDS)) {
			ret = -EOPNOTSUPP;
			goto out_unlock;
		}
		if (opcode == BATTMGR_BAT_PROPERTY_SET && len != sizeof(*request)) {
			ret = -EINVAL;
			goto out_unlock;
		}
		if (opcode == BATTMGR_CHG_CTRL_LIMIT_EN && len != sizeof(*limit)) {
			ret = -EINVAL;
			goto out_unlock;
		}
		if (battmgr->manual_pair.armed &&
		    (opcode != BATTMGR_CHG_CTRL_LIMIT_EN ||
		     !qcom_battmgr_uke_manual_pair_matches(battmgr, limit))) {
			ret = -ESTALE;
			goto out_unlock;
		}
		/*
		 * Notifications can invalidate the fixed-band observation
		 * between preflight and arming this request.
		 */
		if ((battmgr->control.preconfigured_enable ||
		     battmgr->control.preconfigured_apply) &&
		    battmgr->control.preconfigured_settings_generation !=
		    tx->settings_generation) {
			ret = -ESTALE;
			goto out_unlock;
		}
		admitted_one_shot = battmgr->control.preconfigured_enable &&
			battmgr->control.preconfigured_generation == tx->generation &&
			opcode == BATTMGR_BAT_PROPERTY_SET &&
			le32_to_cpu(request->property) == BATT_CHG_CTRL_EN + 1 &&
			le32_to_cpu(request->value) == 1;
		admitted_one_shot |= battmgr->control.preconfigured_apply &&
			battmgr->control.preconfigured_generation == tx->generation &&
			le32_to_cpu(hdr->owner) == PMIC_GLINK_OWNER_BATTMGR &&
			le32_to_cpu(hdr->type) == PMIC_GLINK_REQ_RESP &&
			opcode == BATTMGR_CHG_CTRL_LIMIT_EN &&
			le32_to_cpu(limit->enable) == 1 &&
			le32_to_cpu(limit->target_soc) == 80 &&
			le32_to_cpu(limit->delta_soc) == 10;
		admitted_one_shot |= battmgr->manual_pair.armed;
		if (!admitted_one_shot && !qcom_battmgr_uke_control_live(battmgr, true)) {
			ret = -EACCES;
			goto out_unlock;
		}
		/* A preceding guard must cover this exact lifecycle generation. */
		if (!admitted_one_shot && (!battmgr->control.measurement_ns ||
		    battmgr->control.measurement_generation != tx->generation ||
		    ktime_get_boottime_ns() - battmgr->control.measurement_ns > 5ULL * NSEC_PER_SEC)) {
			ret = -ESTALE;
			goto out_unlock;
		}
		if (!admitted_one_shot && opcode == BATTMGR_BAT_PROPERTY_SET &&
		    !((battmgr->control.may_enable &&
		       le32_to_cpu(request->property) == BATT_CHG_CTRL_EN + 1 &&
		       le32_to_cpu(request->value) <= 1) ||
		      (IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_CURRENT) &&
		       battmgr->control.current_admitted && le32_to_cpu(request->property) == 12 &&
		       le32_to_cpu(request->value) >= battmgr->control.current_min_ua &&
		       le32_to_cpu(request->value) <= battmgr->control.current_max_ua))) {
			ret = -EOPNOTSUPP;
			goto out_unlock;
		}
	}
	if (!observe_fcc && opcode == BATTMGR_BAT_PROPERTY_GET &&
	    len == sizeof(*request) && le32_to_cpu(request->property) == UKE_BATT_FCC_WIRE &&
	    (!IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_CURRENT) ||
	     !battmgr->control.current_admitted || !qcom_battmgr_uke_control_live(battmgr, true))) {
		ret = -EACCES;
		goto out_unlock;
	}

	if (opcode == BATTMGR_REQUEST_NOTIFICATION &&
	    len != sizeof(struct qcom_battmgr_enable_request)) {
		ret = -EINVAL;
		goto out_unlock;
	}
	if (shutdown && (!uke_shutdown_notify || len != sizeof(*hdr) ||
			 le32_to_cpu(hdr->owner) != PMIC_GLINK_OWNER_BATTMGR ||
			 le32_to_cpu(hdr->type) != PMIC_GLINK_REQ_RESP)) {
		ret = -EACCES;
		goto out_unlock;
	}
	if (!shutdown && opcode != BATTMGR_REQUEST_NOTIFICATION &&
	    opcode != BATTMGR_CHG_CTRL_LIMIT_EN &&
	    (len != sizeof(*request) ||
	     (opcode != BATTMGR_BAT_PROPERTY_GET && opcode != BATTMGR_USB_PROPERTY_GET &&
	      opcode != BATTMGR_USB_PROPERTY_SET && opcode != BATTMGR_WLS_PROPERTY_GET &&
	      opcode != BATTMGR_BAT_PROPERTY_SET && opcode != UKE_INPUT_SUSPEND_GET &&
	      opcode != UKE_INPUT_SUSPEND_SET))) {
		ret = -EOPNOTSUPP;
		goto out_unlock;
	}
	if (opcode == BATTMGR_CHG_CTRL_LIMIT_EN &&
	    len != sizeof(struct qcom_battmgr_charge_ctrl_request)) {
		ret = -EINVAL;
		goto out_unlock;
	}
	if (IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_OEM_STATUS) &&
	    opcode == BATTMGR_BAT_PROPERTY_GET &&
	    (le32_to_cpu(request->property) == BATT_CHG_CTRL_LIM ||
	     le32_to_cpu(request->property) == BATT_CHG_CTRL_LIM_MAX ||
	     le32_to_cpu(request->property) == UKE_BATT_POWER_NOW_WIRE)) {
		if (le32_to_cpu(hdr->owner) != PMIC_GLINK_OWNER_BATTMGR ||
		    le32_to_cpu(hdr->type) != PMIC_GLINK_REQ_RESP ||
		    request->battery || request->value) {
			ret = -EACCES;
			goto out_unlock;
		}
		/* Preserve raw observations outside the standard property state. */
		oem_status = true;
	}
	if (IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_OEM_STATUS) &&
	    opcode == BATTMGR_USB_PROPERTY_GET) {
		u32 property = le32_to_cpu(request->property);

		/* These fitted USB values are consumed directly by their reader. */
		oem_status = property == UKE_USB_REAL_TYPE ||
			     property == UKE_USB_TYPEC_COMPLIANT;
	}

reserve:
	/* Bind the request to its original epoch when reserving the transaction. */
	if (obs) {
		ret = qcom_battmgr_uke_observation_check(battmgr, obs);
		if (ret)
			goto out_unlock;
	}

	reinit_completion(&battmgr->ack);
	battmgr->error = 0;
	tx->raw_result = 0;
	tx->response_len = 0;
	tx->opcode = opcode;
	tx->mifc_wide = wide;
	tx->mifc_scalar = scalar;
	if (wide)
		tx->property = le32_to_cpu(wide_request->property);
	else
		tx->property = shutdown || opcode == BATTMGR_REQUEST_NOTIFICATION ||
			       opcode == BATTMGR_CHG_CTRL_LIMIT_EN ? 0 :
			       le32_to_cpu(request->property);
	tx->request_session = tx->ready_session;
	generation = tx->generation;
	tx->deadline = jiffies + HZ;
	if (obs && uke_snapshot_kind(obs->kind) && time_after(tx->deadline, obs->deadline))
		tx->deadline = obs->deadline;
	if (opcode == BATTMGR_CHG_CTRL_LIMIT_EN ||
	    opcode == BATTMGR_BAT_PROPERTY_SET || night_set)
		tx->settings_generation++;
	/* A response to a scoped read cannot match until the packet is queued. */
	tx->pending = !guarded;
	spin_unlock_irqrestore(&tx->lock, flags);

	if (guarded) {
		struct qcom_battmgr_uke_observation_send send = {
			.battmgr = battmgr,
			.observation = obs,
		};
		const struct pmic_glink_send_guard send_guard = {
			.lock = &tx->lock,
			.validate = qcom_battmgr_uke_observation_validate_send,
			.queued = qcom_battmgr_uke_observation_queued,
			.context = &send,
			.deadline = tx->deadline,
		};

		ret = pmic_glink_send_guarded(battmgr->client, data, len, &send_guard);
		unsent = ret < 0;
	} else {
		ret = pmic_glink_send(battmgr->client, data, len);
	}
	send_ret = ret;
	if (ret < 0)
		goto out_finish;
	now = jiffies;
	left = time_before(now, tx->deadline) ? tx->deadline - now : 0;
	timed_out = !left || !wait_for_completion_timeout(&battmgr->ack, left);
out_finish:
	spin_lock_irqsave(&tx->lock, flags);
	quarantined = tx->desynced;
	/* A matching reply may already have been stored before the deadline. */
	if (timed_out && !tx->response_len)
		ret = -ETIMEDOUT;
	if (ret < 0) {
		/* Scoped authentication replies have their own quarantine. */
		if (!unsent && !authentication)
			tx->desynced = true;
	} else if (battmgr->error) {
		ret = battmgr->error;
	} else if (!battmgr->service_up || tx->generation != generation) {
		ret = opcode == BATTMGR_USB_PROPERTY_SET || opcode == BATTMGR_BAT_PROPERTY_SET ||
		      opcode == BATTMGR_CHG_CTRL_LIMIT_EN || opcode == UKE_INPUT_SUSPEND_SET ? -ESTALE : -EAGAIN;
	} else if (!tx->response_len) {
		ret = -EPROTO;
		if (!authentication)
			tx->desynced = true;
	} else if (obs) {
		/* The scoped caller consumes the reply without publishing cache state. */
		ret = qcom_battmgr_uke_observation_check(battmgr, obs);
		if (!ret && wide && obs->mifc_step == UKE_MIFC_READ_REPLY)
			qcom_battmgr_uke_mifc_swap_words(obs->mifc_reply,
							 &tx->response.xm_wide.payload);
	} else {
		/* Receive copied the matching response; only this caller commits it. */
		/* Enable payload semantics are unknown; only its envelope was observed. */
		if (opcode == UKE_INPUT_SUSPEND_GET && !oem_status) {
			u32 value = le32_to_cpu(tx->response.intval.value);

			if (value > 1)
				battmgr->error = -ENODATA;
			else
				battmgr->control.input_suspended = value;
		} else if (!oem_status && opcode == BATTMGR_BAT_PROPERTY_GET &&
			   tx->property == UKE_BATT_FCC_WIRE) {
			u32 current_ua = le32_to_cpu(tx->response.intval.value);

			if (!current_ua || current_ua > INT_MAX)
				battmgr->error = -ENODATA;
			else
				battmgr->control.current_ua = current_ua;
		} else if (!oem_status && !shutdown && opcode != BATTMGR_REQUEST_NOTIFICATION &&
			   opcode != BATTMGR_CHG_CTRL_LIMIT_EN &&
		    opcode != BATTMGR_BAT_PROPERTY_SET && opcode != UKE_INPUT_SUSPEND_SET)
			qcom_battmgr_sm8350_callback(battmgr, &tx->response, tx->response_len);
		ret = battmgr->error;
	}
	if (authentication && ret && !unsent)
		tx->mifc_uncertain = true;
	if (wide)
		memzero_explicit(&tx->response, sizeof(tx->response));
	tx->mifc_wide = false;
	tx->mifc_scalar = false;
	tx->pending = false;
	battmgr->error = ret;
	quarantined = !quarantined && tx->desynced;
	spin_unlock_irqrestore(&tx->lock, flags);
	if (quarantined)
		dev_warn_ratelimited(battmgr->dev,
			"quarantined RPC opcode %#x property %#x: send %d, request %d\n",
			opcode, tx->property, send_ret, ret);
	return ret;
out_unlock:
	spin_unlock_irqrestore(&tx->lock, flags);
	return ret;
}

static int qcom_battmgr_request(struct qcom_battmgr *battmgr, void *data, size_t len)
{
	unsigned long left;
	int ret;

	if (battmgr->variant == QCOM_BATTMGR_UKE)
		return qcom_battmgr_uke_request(battmgr, data, len, false, NULL);

	reinit_completion(&battmgr->ack);

	battmgr->error = 0;

	ret = pmic_glink_send(battmgr->client, data, len);
	if (ret < 0)
		return ret;

	left = wait_for_completion_timeout(&battmgr->ack, HZ);
	if (!left)
		return -ETIMEDOUT;

	return battmgr->error;
}

static int qcom_battmgr_uke_shutdown_notify(struct notifier_block *nb,
					    unsigned long action, void *unused)
{
	struct qcom_battmgr *battmgr = container_of(nb, struct qcom_battmgr, shutdown_nb);
	struct pmic_glink_hdr request = {
		.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.opcode = cpu_to_le32(BATTMGR_SHUTDOWN_REQUEST),
	};
	ktime_t start;
	int ret;

	if (action != SYS_RESTART && action != SYS_POWER_OFF)
		return NOTIFY_DONE;
	if (!mutex_trylock(&battmgr->lock)) {
		dev_warn(battmgr->dev, "PMIC shutdown notification skipped while a request is pending\n");
		return NOTIFY_DONE;
	}

	start = ktime_get();
	ret = qcom_battmgr_request(battmgr, &request, sizeof(request));
	mutex_unlock(&battmgr->lock);
	if (ret)
		dev_warn(battmgr->dev, "PMIC shutdown notification failed: %d\n", ret);
	else
		dev_info(battmgr->dev, "PMIC shutdown reply received in %lld us\n",
			 ktime_us_delta(ktime_get(), start));
	return NOTIFY_DONE;
}

/* Uke inserts BATT_CONSTANT_CURRENT at wire ID 12 in the OEM protocol. */
static int qcom_battmgr_uke_battery_property(int property, bool to_wire)
{
	if (to_wire) {
		if (property < 0 || property > BATT_CHG_CTRL_END_THR)
			return -EINVAL;
		return property >= BATT_TEMP ? property + 1 : property;
	}

	if (property < 0 || property > BATT_CHG_CTRL_END_THR + 1 ||
	    property == BATT_TEMP)
		return -EINVAL;
	return property > BATT_TEMP ? property - 1 : property;
}

static int qcom_battmgr_request_property(struct qcom_battmgr *battmgr, int opcode,
					 int property, u32 value)
{
	struct qcom_battmgr_property_request request = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.hdr.opcode = cpu_to_le32(opcode),
		.battery = cpu_to_le32(0),
		.property = cpu_to_le32(property),
		.value = cpu_to_le32(value),
	};

	if (battmgr->variant == QCOM_BATTMGR_UKE) {
		if (opcode == BATTMGR_BAT_PROPERTY_SET)
			return -EOPNOTSUPP;
		if (opcode == BATTMGR_BAT_PROPERTY_GET) {
			/* OEM power units are unqualified; userspace can use voltage/current. */
			if (property == BATT_POWER_NOW)
				return -ENODATA;
			property = qcom_battmgr_uke_battery_property(property, true);
			if (property < 0)
				return property;
			request.property = cpu_to_le32(property);
		}
	}

	return qcom_battmgr_request(battmgr, &request, sizeof(request));
}

static int qcom_battmgr_update_status(struct qcom_battmgr *battmgr)
{
	struct qcom_battmgr_update_request request = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.hdr.opcode = cpu_to_le32(BATTMGR_BAT_STATUS),
		.battery_id = cpu_to_le32(0),
	};

	return qcom_battmgr_request(battmgr, &request, sizeof(request));
}

static int qcom_battmgr_update_info(struct qcom_battmgr *battmgr)
{
	struct qcom_battmgr_update_request request = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.hdr.opcode = cpu_to_le32(BATTMGR_BAT_INFO),
		.battery_id = cpu_to_le32(0),
	};

	return qcom_battmgr_request(battmgr, &request, sizeof(request));
}

static int qcom_battmgr_update_charge_time(struct qcom_battmgr *battmgr)
{
	struct qcom_battmgr_charge_time_request request = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.hdr.opcode = cpu_to_le32(BATTMGR_BAT_CHARGE_TIME),
		.battery_id = cpu_to_le32(0),
		.percent = cpu_to_le32(100),
	};

	return qcom_battmgr_request(battmgr, &request, sizeof(request));
}

static int qcom_battmgr_update_discharge_time(struct qcom_battmgr *battmgr)
{
	struct qcom_battmgr_discharge_time_request request = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.hdr.opcode = cpu_to_le32(BATTMGR_BAT_DISCHARGE_TIME),
		.battery_id = cpu_to_le32(0),
		.rate = cpu_to_le32(0),
	};

	return qcom_battmgr_request(battmgr, &request, sizeof(request));
}

static const u8 sm8350_bat_prop_map[] = {
	[POWER_SUPPLY_PROP_STATUS] = BATT_STATUS,
	[POWER_SUPPLY_PROP_HEALTH] = BATT_HEALTH,
	[POWER_SUPPLY_PROP_PRESENT] = BATT_PRESENT,
	[POWER_SUPPLY_PROP_CHARGE_TYPE] = BATT_CHG_TYPE,
	[POWER_SUPPLY_PROP_CAPACITY] = BATT_CAPACITY,
	[POWER_SUPPLY_PROP_VOLTAGE_OCV] = BATT_VOLT_OCV,
	[POWER_SUPPLY_PROP_VOLTAGE_NOW] = BATT_VOLT_NOW,
	[POWER_SUPPLY_PROP_VOLTAGE_MAX] = BATT_VOLT_MAX,
	[POWER_SUPPLY_PROP_CURRENT_NOW] = BATT_CURR_NOW,
	[POWER_SUPPLY_PROP_TEMP] = BATT_TEMP,
	[POWER_SUPPLY_PROP_TECHNOLOGY] = BATT_TECHNOLOGY,
	[POWER_SUPPLY_PROP_CHARGE_COUNTER] =  BATT_CHG_COUNTER,
	[POWER_SUPPLY_PROP_CYCLE_COUNT] = BATT_CYCLE_COUNT,
	[POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN] =  BATT_CHG_FULL_DESIGN,
	[POWER_SUPPLY_PROP_CHARGE_FULL] = BATT_CHG_FULL,
	[POWER_SUPPLY_PROP_MODEL_NAME] = BATT_MODEL_NAME,
	[POWER_SUPPLY_PROP_TIME_TO_FULL_AVG] = BATT_TTF_AVG,
	[POWER_SUPPLY_PROP_TIME_TO_EMPTY_AVG] = BATT_TTE_AVG,
	[POWER_SUPPLY_PROP_INTERNAL_RESISTANCE] = BATT_RESISTANCE,
	[POWER_SUPPLY_PROP_STATE_OF_HEALTH] = BATT_SOH,
	[POWER_SUPPLY_PROP_POWER_NOW] = BATT_POWER_NOW,
	[POWER_SUPPLY_PROP_CHARGE_CONTROL_START_THRESHOLD] = BATT_CHG_CTRL_START_THR,
	[POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD] = BATT_CHG_CTRL_END_THR,
};

static bool qcom_battmgr_uke_observation_epoch(struct qcom_battmgr *battmgr,
					      u64 *epoch)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	unsigned long flags;
	bool available;

	spin_lock_irqsave(&tx->lock, flags);
	available = battmgr->service_up && !tx->desynced &&
		    !tx->suspended && !tx->removing;
	*epoch = ((u64)tx->generation << 32) | tx->settings_generation;
	spin_unlock_irqrestore(&tx->lock, flags);
	return available;
}

static bool qcom_battmgr_uke_event_power_valid(
		const struct qcom_battmgr_uke_event_power *sample, u64 epoch, u64 now)
{
	return sample->started_ns && epoch == sample->epoch &&
	       now >= sample->started_ns &&
	       now - sample->started_ns <= BATTMGR_UKE_EVENT_POWER_NS;
}

static int qcom_battmgr_uke_get_pack_meter(struct power_supply *psy,
					   enum power_supply_property psp,
					   union power_supply_propval *val)
{
	struct qcom_battmgr *battmgr = power_supply_get_drvdata(psy);
	struct qcom_battmgr_uke_event_power *sample = &battmgr->event_power;
	bool event = current_work() == &psy->changed_work;
	bool coherent;
	u64 before, after, started_ns;
	u32 voltage;
	s32 amperage;
	s64 power;
	int ret;

	guard(mutex)(&battmgr->lock);
	if (psp == POWER_SUPPLY_PROP_CAPACITY) {
		/* Copy this reply before another client can update the cache. */
		ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET,
						    BATT_CAPACITY, 0);
		if (ret)
			return ret;
		if (battmgr->status.percent > 100)
			return -ENODATA;
		val->intval = battmgr->status.percent;
		return 0;
	}

	started_ns = ktime_get_boottime_ns();
	coherent = (event || psp == POWER_SUPPLY_PROP_POWER_NOW) &&
		   qcom_battmgr_uke_observation_epoch(battmgr, &before);
	if (psp != POWER_SUPPLY_PROP_POWER_NOW) {
		ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET,
						    sm8350_bat_prop_map[psp], 0);
		if (ret) {
			if (event)
				sample->started_ns = 0;
			return ret;
		}
		val->intval = psp == POWER_SUPPLY_PROP_VOLTAGE_NOW ?
			(int)battmgr->status.voltage_now : battmgr->status.current_now;

		if (!event)
			return 0;
		if (!coherent || !qcom_battmgr_uke_observation_epoch(battmgr, &after) ||
		    before != after) {
			sample->started_ns = 0;
		} else if (psp == POWER_SUPPLY_PROP_VOLTAGE_NOW) {
			*sample = (struct qcom_battmgr_uke_event_power) {
				.epoch = before,
				.started_ns = started_ns,
				.voltage_uv = battmgr->status.voltage_now,
			};
		} else if (qcom_battmgr_uke_event_power_valid(sample, before,
							     ktime_get_boottime_ns())) {
			sample->current_ua = battmgr->status.current_now;
			sample->complete = true;
		}
		return 0;
	}

	/* The battery change worker emits voltage and current before power. */
	if (event && coherent && sample->complete &&
	    qcom_battmgr_uke_event_power_valid(sample, before, started_ns)) {
		voltage = sample->voltage_uv;
		amperage = sample->current_ua;
		sample->started_ns = 0;
	} else {
		if (event)
			sample->started_ns = 0;
		if (!coherent)
			return event ? -ENODATA : -EAGAIN;
		/* OEM power units are unknown; derive uW from fresh uV/uA. */
		ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET,
						    BATT_VOLT_NOW, 0);
		if (ret)
			return ret;
		/* A battery notification can change settings without a new link. */
		if (!qcom_battmgr_uke_observation_epoch(battmgr, &after) || before != after)
			return event ? -ENODATA : -EAGAIN;
		ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET,
						    BATT_CURR_NOW, 0);
		if (ret)
			return ret;
		if (!qcom_battmgr_uke_observation_epoch(battmgr, &after) || before != after)
			return event ? -ENODATA : -EAGAIN;
		voltage = battmgr->status.voltage_now;
		amperage = battmgr->status.current_now;
	}

	power = div_s64((s64)voltage * amperage, 1000000);
	if (power < INT_MIN || power > INT_MAX)
		return -ERANGE;
	val->intval = power;
	return 0;
}

static int qcom_battmgr_bat_sc8280xp_update(struct qcom_battmgr *battmgr,
					    enum power_supply_property psp)
{
	int ret;

	mutex_lock(&battmgr->lock);

	if (!battmgr->info.valid) {
		ret = qcom_battmgr_update_info(battmgr);
		if (ret < 0)
			goto out_unlock;
		battmgr->info.valid = true;
	}

	ret = qcom_battmgr_update_status(battmgr);
	if (ret < 0)
		goto out_unlock;

	if (psp == POWER_SUPPLY_PROP_TIME_TO_FULL_AVG) {
		ret = qcom_battmgr_update_charge_time(battmgr);
		if (ret < 0) {
			ret = -ENODATA;
			goto out_unlock;
		}
	}

	if (psp == POWER_SUPPLY_PROP_TIME_TO_EMPTY_AVG) {
		ret = qcom_battmgr_update_discharge_time(battmgr);
		if (ret < 0) {
			ret = -ENODATA;
			goto out_unlock;
		}
	}

out_unlock:
	mutex_unlock(&battmgr->lock);
	return ret;
}

/*
 * Coldplug may start before the remote service has appeared. The ordinary
 * battery identity readers share one probe-relative budget. Service loss
 * after the first notification uses the normal error path.
 */
static int qcom_battmgr_uke_wait_initial_service(struct qcom_battmgr *battmgr,
						enum power_supply_property psp)
{
	unsigned long now = jiffies, deadline = battmgr->initial_service_deadline;
	long ret;

	if (battmgr->variant != QCOM_BATTMGR_UKE ||
	    (psp != POWER_SUPPLY_PROP_PRESENT &&
	     psp != POWER_SUPPLY_PROP_CHARGE_FULL &&
	     psp != POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN) ||
	    time_after_eq(now, deadline))
		return -EAGAIN;

	ret = wait_event_killable_timeout(battmgr->initial_service_wait,
					 smp_load_acquire(&battmgr->initial_service_done),
					 deadline - now);
	if (ret < 0)
		return ret;

	return READ_ONCE(battmgr->service_up) ? 0 : -EAGAIN;
}

static int qcom_battmgr_uke_get_charge_status(struct qcom_battmgr *battmgr,
					      union power_supply_propval *val)
{
	static const unsigned int confirm[] = {
		BATT_CURR_NOW, BATT_CAPACITY, BATT_CHG_CTRL_EN, BATT_CHG_CTRL_END_THR,
	};
	unsigned int end, i;
	u64 before, after;
	bool coherent;
	int ret;

	guard(mutex)(&battmgr->lock);
	coherent = qcom_battmgr_uke_observation_epoch(battmgr, &before);
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET,
					    BATT_STATUS, 0);
	if (ret)
		return ret;
	val->intval = battmgr->status.status;

	/* The raw charging flag can remain set above a partial cap while
	 * the pack is discharging. Cached data only selects candidates.
	 */
	end = battmgr->info.charge_ctrl_end;
	if (!coherent || val->intval != POWER_SUPPLY_STATUS_CHARGING ||
	    !end || end >= 100 || battmgr->status.percent > 100 ||
	    battmgr->status.percent < end)
		return 0;

	for (i = 0; i < ARRAY_SIZE(confirm); i++) {
		ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET,
						    confirm[i], 0);
		if (ret || !qcom_battmgr_uke_observation_epoch(battmgr, &after) ||
		    before != after)
			return 0;
		if (i == 0 && battmgr->status.current_now > 0)
			return 0;
	}
	if (!battmgr->control.enabled || battmgr->info.charge_ctrl_end != end ||
	    battmgr->status.percent < end || battmgr->status.percent > 100)
		return 0;

	/* A cable removal can leave the firmware battery status stale. */
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET, USB_ONLINE, 0);
	if (!ret && battmgr->usb.online &&
	    qcom_battmgr_uke_observation_epoch(battmgr, &after) && before == after)
		val->intval = POWER_SUPPLY_STATUS_NOT_CHARGING;
	return 0;
}

static int qcom_battmgr_uke_health(u32 raw)
{
	/*
	 * Uke reports MiCode 5712080a health codes, without UNDERVOLTAGE.
	 * Translate only for power_supply. Keep firmware values for policy.
	 */
	static const u8 health[] = {
		[0] = POWER_SUPPLY_HEALTH_UNKNOWN,
		[1] = POWER_SUPPLY_HEALTH_GOOD,
		[2] = POWER_SUPPLY_HEALTH_OVERHEAT,
		[3] = POWER_SUPPLY_HEALTH_DEAD,
		[4] = POWER_SUPPLY_HEALTH_OVERVOLTAGE,
		[5] = POWER_SUPPLY_HEALTH_UNSPEC_FAILURE,
		[6] = POWER_SUPPLY_HEALTH_COLD,
		[7] = POWER_SUPPLY_HEALTH_WATCHDOG_TIMER_EXPIRE,
		[8] = POWER_SUPPLY_HEALTH_SAFETY_TIMER_EXPIRE,
		[9] = POWER_SUPPLY_HEALTH_OVERCURRENT,
		[10] = POWER_SUPPLY_HEALTH_CALIBRATION_REQUIRED,
		[11] = POWER_SUPPLY_HEALTH_WARM,
		[12] = POWER_SUPPLY_HEALTH_COOL,
		[13] = POWER_SUPPLY_HEALTH_HOT,
		[14] = POWER_SUPPLY_HEALTH_NO_BATTERY,
	};

	return raw < ARRAY_SIZE(health) ? health[raw] : POWER_SUPPLY_HEALTH_UNKNOWN;
}

static int qcom_battmgr_bat_readback(struct qcom_battmgr *battmgr,
				     enum qcom_battmgr_unit unit,
				     enum power_supply_property psp,
				     union power_supply_propval *val)
{
	switch (psp) {
	case POWER_SUPPLY_PROP_STATUS:
		val->intval = battmgr->status.status;
		break;
	case POWER_SUPPLY_PROP_CHARGE_TYPE:
		val->intval = battmgr->info.charge_type;
		break;
	case POWER_SUPPLY_PROP_HEALTH:
		val->intval = battmgr->variant == QCOM_BATTMGR_UKE ?
			qcom_battmgr_uke_health(battmgr->status.health) :
			(int)battmgr->status.health;
		break;
	case POWER_SUPPLY_PROP_PRESENT:
		val->intval = battmgr->info.present;
		break;
	case POWER_SUPPLY_PROP_TECHNOLOGY:
		val->intval = battmgr->info.technology;
		break;
	case POWER_SUPPLY_PROP_CYCLE_COUNT:
		val->intval = battmgr->info.cycle_count;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_MAX_DESIGN:
		val->intval = battmgr->info.voltage_max_design;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_MAX:
		val->intval = battmgr->info.voltage_max;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		val->intval = battmgr->status.voltage_now;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_OCV:
		val->intval = battmgr->status.voltage_ocv;
		break;
	case POWER_SUPPLY_PROP_CURRENT_NOW:
		val->intval = battmgr->status.current_now;
		break;
	case POWER_SUPPLY_PROP_POWER_NOW:
		val->intval = battmgr->status.power_now;
		break;
	case POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN:
		if (unit != QCOM_BATTMGR_UNIT_mAh)
			return -ENODATA;
		val->intval = battmgr->info.design_capacity;
		break;
	case POWER_SUPPLY_PROP_CHARGE_FULL:
		if (unit != QCOM_BATTMGR_UNIT_mAh)
			return -ENODATA;
		val->intval = battmgr->info.last_full_capacity;
		break;
	case POWER_SUPPLY_PROP_CHARGE_EMPTY:
		if (unit != QCOM_BATTMGR_UNIT_mAh)
			return -ENODATA;
		val->intval = battmgr->info.capacity_low;
		break;
	case POWER_SUPPLY_PROP_CHARGE_NOW:
		if (unit != QCOM_BATTMGR_UNIT_mAh)
			return -ENODATA;
		val->intval = battmgr->status.capacity;
		break;
	case POWER_SUPPLY_PROP_CHARGE_COUNTER:
		val->intval = battmgr->info.charge_count;
		break;
	case POWER_SUPPLY_PROP_ENERGY_FULL_DESIGN:
		if (unit != QCOM_BATTMGR_UNIT_mWh)
			return -ENODATA;
		val->intval = battmgr->info.design_capacity;
		break;
	case POWER_SUPPLY_PROP_ENERGY_FULL:
		if (unit != QCOM_BATTMGR_UNIT_mWh)
			return -ENODATA;
		val->intval = battmgr->info.last_full_capacity;
		break;
	case POWER_SUPPLY_PROP_ENERGY_EMPTY:
		if (unit != QCOM_BATTMGR_UNIT_mWh)
			return -ENODATA;
		val->intval = battmgr->info.capacity_low;
		break;
	case POWER_SUPPLY_PROP_ENERGY_NOW:
		if (unit != QCOM_BATTMGR_UNIT_mWh)
			return -ENODATA;
		val->intval = battmgr->status.capacity;
		break;
	case POWER_SUPPLY_PROP_CAPACITY:
		if (battmgr->status.percent == (unsigned int)-1)
			return -ENODATA;
		val->intval = battmgr->status.percent;
		break;
	case POWER_SUPPLY_PROP_TEMP:
		val->intval = battmgr->status.temperature;
		break;
	case POWER_SUPPLY_PROP_INTERNAL_RESISTANCE:
		val->intval = battmgr->status.resistance;
		break;
	case POWER_SUPPLY_PROP_STATE_OF_HEALTH:
		val->intval = battmgr->status.soh_percent;
		break;
	case POWER_SUPPLY_PROP_TIME_TO_EMPTY_AVG:
		val->intval = battmgr->status.discharge_time;
		break;
	case POWER_SUPPLY_PROP_TIME_TO_FULL_AVG:
		val->intval = battmgr->status.charge_time;
		break;
	case POWER_SUPPLY_PROP_CHARGE_CONTROL_START_THRESHOLD:
		val->intval = battmgr->info.charge_ctrl_start;
		break;
	case POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD:
		val->intval = battmgr->info.charge_ctrl_end;
		break;
	case POWER_SUPPLY_PROP_MANUFACTURE_YEAR:
		val->intval = battmgr->info.year;
		break;
	case POWER_SUPPLY_PROP_MANUFACTURE_MONTH:
		val->intval = battmgr->info.month;
		break;
	case POWER_SUPPLY_PROP_MANUFACTURE_DAY:
		val->intval = battmgr->info.day;
		break;
	case POWER_SUPPLY_PROP_MODEL_NAME:
		val->strval = battmgr->info.model_number;
		break;
	case POWER_SUPPLY_PROP_MANUFACTURER:
		val->strval = battmgr->info.oem_info;
		break;
	case POWER_SUPPLY_PROP_SERIAL_NUMBER:
		val->strval = battmgr->info.serial_number;
		break;
	default:
		return -EINVAL;
	}

	return 0;
}

static int qcom_battmgr_bat_get_property(struct power_supply *psy,
					 enum power_supply_property psp,
					 union power_supply_propval *val)
{
	struct qcom_battmgr *battmgr = power_supply_get_drvdata(psy);
	enum qcom_battmgr_unit unit = battmgr->unit;
	int ret;

	if (!READ_ONCE(battmgr->service_up)) {
		ret = qcom_battmgr_uke_wait_initial_service(battmgr, psp);
		if (ret)
			return ret;
	}

	if (IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_THRESHOLDS) &&
	    battmgr->variant == QCOM_BATTMGR_UKE && psp == POWER_SUPPLY_PROP_STATUS)
		return qcom_battmgr_uke_get_charge_status(battmgr, val);

	if (battmgr->variant == QCOM_BATTMGR_UKE &&
	    (psp == POWER_SUPPLY_PROP_CAPACITY ||
	     psp == POWER_SUPPLY_PROP_VOLTAGE_NOW ||
	     psp == POWER_SUPPLY_PROP_CURRENT_NOW ||
	     psp == POWER_SUPPLY_PROP_POWER_NOW))
		return qcom_battmgr_uke_get_pack_meter(psy, psp, val);

	if (battmgr->variant == QCOM_BATTMGR_SC8280XP ||
	    battmgr->variant == QCOM_BATTMGR_X1E80100) {
		ret = qcom_battmgr_bat_sc8280xp_update(battmgr, psp);
		return ret ?: qcom_battmgr_bat_readback(battmgr, unit, psp, val);
	}

	if (psp >= ARRAY_SIZE(sm8350_bat_prop_map))
		return -EINVAL;

	/* Copy the result before another request can replace the response. */
	guard(mutex)(&battmgr->lock);
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET,
					    sm8350_bat_prop_map[psp], 0);
	return ret ?: qcom_battmgr_bat_readback(battmgr, unit, psp, val);
}

static int qcom_battmgr_set_charge_control(struct qcom_battmgr *battmgr,
					   u32 target_soc, u32 delta_soc)
{
	struct qcom_battmgr_charge_ctrl_request request = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.hdr.opcode = cpu_to_le32(BATTMGR_CHG_CTRL_LIMIT_EN),
		.enable = cpu_to_le32(1),
		.target_soc = cpu_to_le32(target_soc),
		.delta_soc = cpu_to_le32(delta_soc),
	};

	return qcom_battmgr_request(battmgr, &request, sizeof(request));
}

static int qcom_battmgr_set_charge_start_threshold(struct qcom_battmgr *battmgr, int start_soc)
{
	u32 target_soc, delta_soc;
	int ret;

	if (battmgr->variant == QCOM_BATTMGR_UKE)
		return qcom_battmgr_uke_standard_threshold(battmgr, start_soc, true);

	start_soc = clamp(start_soc, CHARGE_CTRL_START_THR_MIN, CHARGE_CTRL_START_THR_MAX);

	/*
	 * If the new start threshold is larger than the old end threshold,
	 * move the end threshold one step (DELTA_SOC) after the new start
	 * threshold.
	 */
	if (start_soc > battmgr->info.charge_ctrl_end) {
		target_soc = start_soc + CHARGE_CTRL_DELTA_SOC;
		target_soc = min_t(u32, target_soc, CHARGE_CTRL_END_THR_MAX);
		delta_soc = target_soc - start_soc;
		delta_soc = min_t(u32, delta_soc, CHARGE_CTRL_DELTA_SOC);
	} else {
		target_soc =  battmgr->info.charge_ctrl_end;
		delta_soc = battmgr->info.charge_ctrl_end - start_soc;
	}

	mutex_lock(&battmgr->lock);
	ret = qcom_battmgr_set_charge_control(battmgr, target_soc, delta_soc);
	mutex_unlock(&battmgr->lock);
	if (!ret) {
		battmgr->info.charge_ctrl_start = start_soc;
		battmgr->info.charge_ctrl_end = target_soc;
	}

	return ret;
}

static int qcom_battmgr_set_charge_end_threshold(struct qcom_battmgr *battmgr, int end_soc)
{
	u32 delta_soc = CHARGE_CTRL_DELTA_SOC;
	int ret;

	if (battmgr->variant == QCOM_BATTMGR_UKE)
		return qcom_battmgr_uke_standard_threshold(battmgr, end_soc, false);

	end_soc = clamp(end_soc, CHARGE_CTRL_END_THR_MIN, CHARGE_CTRL_END_THR_MAX);

	if (battmgr->info.charge_ctrl_start && end_soc > battmgr->info.charge_ctrl_start)
		delta_soc = end_soc - battmgr->info.charge_ctrl_start;

	mutex_lock(&battmgr->lock);
	ret = qcom_battmgr_set_charge_control(battmgr, end_soc, delta_soc);
	mutex_unlock(&battmgr->lock);
	if (!ret) {
		battmgr->info.charge_ctrl_start = end_soc - delta_soc;
		battmgr->info.charge_ctrl_end = end_soc;
	}

	return ret;
}

static int qcom_battmgr_charge_control_thresholds_init(struct qcom_battmgr *battmgr)
{
	int ret;
	u8 en, end_soc, start_soc, delta_soc;

	ret = nvmem_cell_read_u8(battmgr->dev->parent, "charge_limit_en", &en);
	if (!ret && en != 0) {
		ret = nvmem_cell_read_u8(battmgr->dev->parent, "charge_limit_end", &end_soc);
		if (ret < 0)
			return ret;

		ret = nvmem_cell_read_u8(battmgr->dev->parent, "charge_limit_delta", &delta_soc);
		if (ret < 0)
			return ret;

		if (delta_soc >= end_soc)
			return -EINVAL;

		start_soc = end_soc - delta_soc;
		end_soc = clamp(end_soc, CHARGE_CTRL_END_THR_MIN, CHARGE_CTRL_END_THR_MAX);
		start_soc = clamp(start_soc, CHARGE_CTRL_START_THR_MIN, CHARGE_CTRL_START_THR_MAX);

		battmgr->info.charge_ctrl_start = start_soc;
		battmgr->info.charge_ctrl_end = end_soc;
	}

	return 0;
}

static int qcom_battmgr_bat_is_writeable(struct power_supply *psy,
					 enum power_supply_property psp)
{
	switch (psp) {
	case POWER_SUPPLY_PROP_CHARGE_CONTROL_START_THRESHOLD:
	case POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD:
		return 1;
	default:
		return 0;
	}

	return 0;
}

static int qcom_battmgr_bat_set_property(struct power_supply *psy,
					 enum power_supply_property psp,
					 const union power_supply_propval *pval)
{
	struct qcom_battmgr *battmgr = power_supply_get_drvdata(psy);

	if (!battmgr->service_up)
		return -EAGAIN;

	switch (psp) {
	case POWER_SUPPLY_PROP_CHARGE_CONTROL_START_THRESHOLD:
		return qcom_battmgr_set_charge_start_threshold(battmgr, pval->intval);
	case POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD:
		return qcom_battmgr_set_charge_end_threshold(battmgr, pval->intval);
	default:
		return -EINVAL;
	}

	return 0;
}

#include "qcom_battmgr_uke_control.h"

static const enum power_supply_property sc8280xp_bat_props[] = {
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_PRESENT,
	POWER_SUPPLY_PROP_TECHNOLOGY,
	POWER_SUPPLY_PROP_CAPACITY,
	POWER_SUPPLY_PROP_CYCLE_COUNT,
	POWER_SUPPLY_PROP_VOLTAGE_MAX_DESIGN,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_POWER_NOW,
	POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN,
	POWER_SUPPLY_PROP_CHARGE_FULL,
	POWER_SUPPLY_PROP_CHARGE_EMPTY,
	POWER_SUPPLY_PROP_CHARGE_NOW,
	POWER_SUPPLY_PROP_ENERGY_FULL_DESIGN,
	POWER_SUPPLY_PROP_ENERGY_FULL,
	POWER_SUPPLY_PROP_ENERGY_EMPTY,
	POWER_SUPPLY_PROP_ENERGY_NOW,
	POWER_SUPPLY_PROP_TEMP,
	POWER_SUPPLY_PROP_MANUFACTURE_YEAR,
	POWER_SUPPLY_PROP_MANUFACTURE_MONTH,
	POWER_SUPPLY_PROP_MANUFACTURE_DAY,
	POWER_SUPPLY_PROP_MODEL_NAME,
	POWER_SUPPLY_PROP_MANUFACTURER,
	POWER_SUPPLY_PROP_SERIAL_NUMBER,
};

static const struct power_supply_desc sc8280xp_bat_psy_desc = {
	.name = "qcom-battmgr-bat",
	.type = POWER_SUPPLY_TYPE_BATTERY,
	.properties = sc8280xp_bat_props,
	.num_properties = ARRAY_SIZE(sc8280xp_bat_props),
	.get_property = qcom_battmgr_bat_get_property,
};

static const enum power_supply_property x1e80100_bat_props[] = {
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_PRESENT,
	POWER_SUPPLY_PROP_TECHNOLOGY,
	POWER_SUPPLY_PROP_CAPACITY,
	POWER_SUPPLY_PROP_CYCLE_COUNT,
	POWER_SUPPLY_PROP_VOLTAGE_MAX_DESIGN,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_POWER_NOW,
	POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN,
	POWER_SUPPLY_PROP_CHARGE_FULL,
	POWER_SUPPLY_PROP_CHARGE_EMPTY,
	POWER_SUPPLY_PROP_CHARGE_NOW,
	POWER_SUPPLY_PROP_ENERGY_FULL_DESIGN,
	POWER_SUPPLY_PROP_ENERGY_FULL,
	POWER_SUPPLY_PROP_ENERGY_EMPTY,
	POWER_SUPPLY_PROP_ENERGY_NOW,
	POWER_SUPPLY_PROP_TEMP,
	POWER_SUPPLY_PROP_MANUFACTURE_YEAR,
	POWER_SUPPLY_PROP_MANUFACTURE_MONTH,
	POWER_SUPPLY_PROP_MANUFACTURE_DAY,
	POWER_SUPPLY_PROP_MODEL_NAME,
	POWER_SUPPLY_PROP_MANUFACTURER,
	POWER_SUPPLY_PROP_SERIAL_NUMBER,
	POWER_SUPPLY_PROP_CHARGE_CONTROL_START_THRESHOLD,
	POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD,
};

static const struct power_supply_desc x1e80100_bat_psy_desc = {
	.name = "qcom-battmgr-bat",
	.type = POWER_SUPPLY_TYPE_BATTERY,
	.properties = x1e80100_bat_props,
	.num_properties = ARRAY_SIZE(x1e80100_bat_props),
	.get_property = qcom_battmgr_bat_get_property,
	.set_property = qcom_battmgr_bat_set_property,
	.property_is_writeable = qcom_battmgr_bat_is_writeable,
};

static const enum power_supply_property sm8350_bat_props[] = {
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_HEALTH,
	POWER_SUPPLY_PROP_PRESENT,
	POWER_SUPPLY_PROP_CHARGE_TYPE,
	POWER_SUPPLY_PROP_CAPACITY,
	POWER_SUPPLY_PROP_VOLTAGE_OCV,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_VOLTAGE_MAX,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_TEMP,
	POWER_SUPPLY_PROP_TECHNOLOGY,
	POWER_SUPPLY_PROP_CHARGE_COUNTER,
	POWER_SUPPLY_PROP_CYCLE_COUNT,
	POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN,
	POWER_SUPPLY_PROP_CHARGE_FULL,
	POWER_SUPPLY_PROP_MODEL_NAME,
	POWER_SUPPLY_PROP_TIME_TO_FULL_AVG,
	POWER_SUPPLY_PROP_TIME_TO_EMPTY_AVG,
	POWER_SUPPLY_PROP_INTERNAL_RESISTANCE,
	POWER_SUPPLY_PROP_STATE_OF_HEALTH,
	POWER_SUPPLY_PROP_POWER_NOW,
};

static const struct power_supply_desc sm8350_bat_psy_desc = {
	.name = "qcom-battmgr-bat",
	.type = POWER_SUPPLY_TYPE_BATTERY,
	.properties = sm8350_bat_props,
	.num_properties = ARRAY_SIZE(sm8350_bat_props),
	.get_property = qcom_battmgr_bat_get_property,
};

static const enum power_supply_property sm8550_bat_props[] = {
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_HEALTH,
	POWER_SUPPLY_PROP_PRESENT,
	POWER_SUPPLY_PROP_CHARGE_TYPE,
	POWER_SUPPLY_PROP_CAPACITY,
	POWER_SUPPLY_PROP_VOLTAGE_OCV,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_VOLTAGE_MAX,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_TEMP,
	POWER_SUPPLY_PROP_TECHNOLOGY,
	POWER_SUPPLY_PROP_CHARGE_COUNTER,
	POWER_SUPPLY_PROP_CYCLE_COUNT,
	POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN,
	POWER_SUPPLY_PROP_CHARGE_FULL,
	POWER_SUPPLY_PROP_MODEL_NAME,
	POWER_SUPPLY_PROP_TIME_TO_FULL_AVG,
	POWER_SUPPLY_PROP_TIME_TO_EMPTY_AVG,
	POWER_SUPPLY_PROP_INTERNAL_RESISTANCE,
	POWER_SUPPLY_PROP_STATE_OF_HEALTH,
	POWER_SUPPLY_PROP_POWER_NOW,
	POWER_SUPPLY_PROP_CHARGE_CONTROL_START_THRESHOLD,
	POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD,
};

static const struct power_supply_desc sm8550_bat_psy_desc = {
	.name = "qcom-battmgr-bat",
	.type = POWER_SUPPLY_TYPE_BATTERY,
	.properties = sm8550_bat_props,
	.num_properties = ARRAY_SIZE(sm8550_bat_props),
	.get_property = qcom_battmgr_bat_get_property,
	.set_property = qcom_battmgr_bat_set_property,
	.property_is_writeable = qcom_battmgr_bat_is_writeable,
};

static const enum power_supply_property uke_control_bat_props[] = {
	POWER_SUPPLY_PROP_STATUS, POWER_SUPPLY_PROP_HEALTH, POWER_SUPPLY_PROP_PRESENT,
	POWER_SUPPLY_PROP_CHARGE_TYPE, POWER_SUPPLY_PROP_CAPACITY, POWER_SUPPLY_PROP_VOLTAGE_OCV,
	POWER_SUPPLY_PROP_VOLTAGE_NOW, POWER_SUPPLY_PROP_VOLTAGE_MAX, POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_TEMP, POWER_SUPPLY_PROP_TECHNOLOGY, POWER_SUPPLY_PROP_CHARGE_COUNTER,
	POWER_SUPPLY_PROP_CYCLE_COUNT, POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN, POWER_SUPPLY_PROP_CHARGE_FULL,
	POWER_SUPPLY_PROP_MODEL_NAME, POWER_SUPPLY_PROP_TIME_TO_FULL_AVG, POWER_SUPPLY_PROP_TIME_TO_EMPTY_AVG,
	POWER_SUPPLY_PROP_INTERNAL_RESISTANCE, POWER_SUPPLY_PROP_STATE_OF_HEALTH, POWER_SUPPLY_PROP_POWER_NOW,
	POWER_SUPPLY_PROP_CHARGE_CONTROL_START_THRESHOLD, POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD,
#if IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_CURRENT)
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT,
#endif
};

static const struct power_supply_desc uke_control_bat_psy_desc = {
	.name = "qcom-battmgr-bat",
	.type = POWER_SUPPLY_TYPE_BATTERY,
	.properties = uke_control_bat_props,
	.num_properties = ARRAY_SIZE(uke_control_bat_props),
	.get_property = qcom_battmgr_uke_control_get_property,
	.set_property = qcom_battmgr_uke_control_set_property,
	.property_is_writeable = qcom_battmgr_uke_control_is_writeable,
};

static int qcom_battmgr_ac_get_property(struct power_supply *psy,
					enum power_supply_property psp,
					union power_supply_propval *val)
{
	struct qcom_battmgr *battmgr = power_supply_get_drvdata(psy);
	int ret;

	if (!battmgr->service_up)
		return -EAGAIN;

	ret = qcom_battmgr_bat_sc8280xp_update(battmgr, psp);
	if (ret)
		return ret;

	switch (psp) {
	case POWER_SUPPLY_PROP_ONLINE:
		val->intval = battmgr->ac.online;
		break;
	default:
		return -EINVAL;
	}

	return 0;
}

static const enum power_supply_property sc8280xp_ac_props[] = {
	POWER_SUPPLY_PROP_ONLINE,
};

static const struct power_supply_desc sc8280xp_ac_psy_desc = {
	.name = "qcom-battmgr-ac",
	.type = POWER_SUPPLY_TYPE_MAINS,
	.properties = sc8280xp_ac_props,
	.num_properties = ARRAY_SIZE(sc8280xp_ac_props),
	.get_property = qcom_battmgr_ac_get_property,
};

static const u8 sm8350_usb_prop_map[] = {
	[POWER_SUPPLY_PROP_ONLINE] = USB_ONLINE,
	[POWER_SUPPLY_PROP_VOLTAGE_NOW] = USB_VOLT_NOW,
	[POWER_SUPPLY_PROP_VOLTAGE_MAX] = USB_VOLT_MAX,
	[POWER_SUPPLY_PROP_CURRENT_NOW] = USB_CURR_NOW,
	[POWER_SUPPLY_PROP_CURRENT_MAX] = USB_CURR_MAX,
	[POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT] = USB_INPUT_CURR_LIMIT,
	[POWER_SUPPLY_PROP_USB_TYPE] = USB_ADAP_TYPE,
};

static int qcom_battmgr_usb_readback(struct qcom_battmgr *battmgr,
				     enum power_supply_property psp,
				     union power_supply_propval *val)
{
	switch (psp) {
	case POWER_SUPPLY_PROP_ONLINE:
		val->intval = battmgr->usb.online;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		val->intval = battmgr->usb.voltage_now;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_MAX:
		val->intval = battmgr->usb.voltage_max;
		break;
	case POWER_SUPPLY_PROP_CURRENT_NOW:
		val->intval = battmgr->usb.current_now;
		break;
	case POWER_SUPPLY_PROP_CURRENT_MAX:
		val->intval = battmgr->usb.current_max;
		break;
	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
		val->intval = battmgr->usb.current_limit;
		break;
	case POWER_SUPPLY_PROP_USB_TYPE:
		val->intval = battmgr->usb.usb_type;
		break;
	default:
		return -EINVAL;
	}

	return 0;
}

static int qcom_battmgr_uke_get_usb_type(struct qcom_battmgr *battmgr,
                                       union power_supply_propval *val)
{
	u32 generation, type;
	int ret;

	mutex_lock(&battmgr->lock);
	generation = qcom_battmgr_uke_generation(battmgr);
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET,
					  USB_TYPE, 0);
	if (ret)
		goto out;

	/* Retain the legacy type cache for diagnostics and the SDP write gate. */
	type = battmgr->usb.usb_type;
	if (type == POWER_SUPPLY_USB_TYPE_SDP) {
		ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET,
						  USB_ADAP_TYPE, 0);
		if (ret == -EREMOTEIO)
			ret = 0;
		else if (!ret && battmgr->usb.adapter_type == POWER_SUPPLY_USB_TYPE_PD) {
			ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET,
							  USB_ONLINE, 0);
			if (!ret && battmgr->usb.online)
				type = POWER_SUPPLY_USB_TYPE_PD;
		}
	}

	if (!ret && generation != qcom_battmgr_uke_generation(battmgr))
		ret = -EAGAIN;
	if (!ret)
		val->intval = type;
out:
	mutex_unlock(&battmgr->lock);
	return ret;
}

static int qcom_battmgr_usb_get_property(struct power_supply *psy,
					 enum power_supply_property psp,
					 union power_supply_propval *val)
{
	struct qcom_battmgr *battmgr = power_supply_get_drvdata(psy);
	int ret;

	if (!battmgr->service_up)
		return -EAGAIN;

	if (battmgr->variant == QCOM_BATTMGR_UKE && psp == POWER_SUPPLY_PROP_USB_TYPE)
		return qcom_battmgr_uke_get_usb_type(battmgr, val);

	if (battmgr->variant == QCOM_BATTMGR_SC8280XP ||
	    battmgr->variant == QCOM_BATTMGR_X1E80100) {
		ret = qcom_battmgr_bat_sc8280xp_update(battmgr, psp);
		return ret ?: qcom_battmgr_usb_readback(battmgr, psp, val);
	}

	if (psp >= ARRAY_SIZE(sm8350_usb_prop_map))
		return -EINVAL;

	/* Copy this reply before the next reader can replace the USB cache. */
	guard(mutex)(&battmgr->lock);
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET,
					    sm8350_usb_prop_map[psp], 0);
	return ret ?: qcom_battmgr_usb_readback(battmgr, psp, val);
}

static int qcom_battmgr_usb_set_property(struct power_supply *psy,
				       enum power_supply_property psp,
				       const union power_supply_propval *val)
{
	struct qcom_battmgr *battmgr = power_supply_get_drvdata(psy);
	const unsigned int properties[] = {
		USB_ONLINE, USB_TYPE, USB_ADAP_TYPE, USB_CURR_MAX,
	};
	u32 generation;
	int ret;
	unsigned int i;

	if (battmgr->variant != QCOM_BATTMGR_UKE ||
	    psp != POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT)
		return -EOPNOTSUPP;
	if (!battmgr->service_up)
		return -EAGAIN;
	if (val->intval < 0 || val->intval > 500000)
		return -EINVAL;

	mutex_lock(&battmgr->lock);
	generation = qcom_battmgr_uke_generation(battmgr);
	for (i = 0; i < ARRAY_SIZE(properties); i++) {
		ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET,
						  properties[i], 0);
		if (ret)
			goto out;
	}
	if (generation != qcom_battmgr_uke_generation(battmgr)) {
		ret = -EAGAIN;
		goto out;
	}
	/* This first path admits the configured USB2 SDP budget only. */
	if (!battmgr->usb.online ||
	    battmgr->usb.usb_type == POWER_SUPPLY_USB_TYPE_UNKNOWN ||
	    !battmgr->usb.adapter_type || !battmgr->usb.current_max) {
		ret = -EAGAIN;
		goto out;
	}
	if (battmgr->usb.usb_type != POWER_SUPPLY_USB_TYPE_SDP ||
	    battmgr->usb.adapter_type != POWER_SUPPLY_USB_TYPE_SDP ||
	    (unsigned int)val->intval > battmgr->usb.current_max) {
		dev_info_ratelimited(battmgr->dev,
			 "SDP budget refused: type=%u adapter=%u source=%u request=%d uA\n",
			 battmgr->usb.usb_type, battmgr->usb.adapter_type,
			 battmgr->usb.current_max, val->intval);
		ret = -EINVAL;
		goto out;
	}
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_SET,
					  USB_INPUT_CURR_LIMIT, val->intval);
	if (ret)
		goto out;
	/* An ACK alone does not confirm the retained input budget. */
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET,
					  USB_INPUT_CURR_LIMIT, 0);
	if (ret || generation != qcom_battmgr_uke_generation(battmgr) ||
	    battmgr->usb.current_limit > (unsigned int)val->intval) {
		dev_info_ratelimited(battmgr->dev,
			 "SDP budget not confirmed: requested=%d reported=%u uA error=%d\n",
			 val->intval, battmgr->usb.current_limit, ret);
		/* Post-SET uncertainty must not enter the worker's readiness retry. */
		ret = -EREMOTEIO;
	}
out:
	mutex_unlock(&battmgr->lock);
	return ret;
}

static int qcom_battmgr_usb_is_writeable(struct power_supply *psy,
				      enum power_supply_property psp)
{
	struct qcom_battmgr *battmgr = power_supply_get_drvdata(psy);

	return battmgr->variant == QCOM_BATTMGR_UKE &&
	       psp == POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT;
}

static const enum power_supply_property sc8280xp_usb_props[] = {
	POWER_SUPPLY_PROP_ONLINE,
};

static const struct power_supply_desc sc8280xp_usb_psy_desc = {
	.name = "qcom-battmgr-usb",
	.type = POWER_SUPPLY_TYPE_USB,
	.properties = sc8280xp_usb_props,
	.num_properties = ARRAY_SIZE(sc8280xp_usb_props),
	.get_property = qcom_battmgr_usb_get_property,
	.usb_types = BIT(POWER_SUPPLY_USB_TYPE_UNKNOWN) |
		     BIT(POWER_SUPPLY_USB_TYPE_SDP)     |
		     BIT(POWER_SUPPLY_USB_TYPE_DCP)     |
		     BIT(POWER_SUPPLY_USB_TYPE_CDP)     |
		     BIT(POWER_SUPPLY_USB_TYPE_ACA)     |
		     BIT(POWER_SUPPLY_USB_TYPE_C)       |
		     BIT(POWER_SUPPLY_USB_TYPE_PD)      |
		     BIT(POWER_SUPPLY_USB_TYPE_PD_DRP)  |
		     BIT(POWER_SUPPLY_USB_TYPE_PD_PPS)  |
		     BIT(POWER_SUPPLY_USB_TYPE_APPLE_BRICK_ID),
};

static const enum power_supply_property sm8350_usb_props[] = {
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_VOLTAGE_MAX,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_CURRENT_MAX,
	POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT,
	POWER_SUPPLY_PROP_USB_TYPE,
};

static const struct power_supply_desc sm8350_usb_psy_desc = {
	.name = "qcom-battmgr-usb",
	.type = POWER_SUPPLY_TYPE_USB,
	.properties = sm8350_usb_props,
	.num_properties = ARRAY_SIZE(sm8350_usb_props),
	.get_property = qcom_battmgr_usb_get_property,
	.set_property = qcom_battmgr_usb_set_property,
	.property_is_writeable = qcom_battmgr_usb_is_writeable,
	.usb_types = BIT(POWER_SUPPLY_USB_TYPE_UNKNOWN) |
		     BIT(POWER_SUPPLY_USB_TYPE_SDP)     |
		     BIT(POWER_SUPPLY_USB_TYPE_DCP)     |
		     BIT(POWER_SUPPLY_USB_TYPE_CDP)     |
		     BIT(POWER_SUPPLY_USB_TYPE_ACA)     |
		     BIT(POWER_SUPPLY_USB_TYPE_C)       |
		     BIT(POWER_SUPPLY_USB_TYPE_PD)      |
		     BIT(POWER_SUPPLY_USB_TYPE_PD_DRP)  |
		     BIT(POWER_SUPPLY_USB_TYPE_PD_PPS)  |
		     BIT(POWER_SUPPLY_USB_TYPE_APPLE_BRICK_ID),
};

static const u8 sm8350_wls_prop_map[] = {
	[POWER_SUPPLY_PROP_ONLINE] = WLS_ONLINE,
	[POWER_SUPPLY_PROP_VOLTAGE_NOW] = WLS_VOLT_NOW,
	[POWER_SUPPLY_PROP_VOLTAGE_MAX] = WLS_VOLT_MAX,
	[POWER_SUPPLY_PROP_CURRENT_NOW] = WLS_CURR_NOW,
	[POWER_SUPPLY_PROP_CURRENT_MAX] = WLS_CURR_MAX,
};

static int qcom_battmgr_wls_sm8350_update(struct qcom_battmgr *battmgr,
					  enum power_supply_property psp)
{
	unsigned int prop;
	int ret;

	if (psp >= ARRAY_SIZE(sm8350_wls_prop_map))
		return -EINVAL;

	prop = sm8350_wls_prop_map[psp];

	mutex_lock(&battmgr->lock);
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_WLS_PROPERTY_GET, prop, 0);
	mutex_unlock(&battmgr->lock);

	return ret;
}

static int qcom_battmgr_wls_get_property(struct power_supply *psy,
					 enum power_supply_property psp,
					 union power_supply_propval *val)
{
	struct qcom_battmgr *battmgr = power_supply_get_drvdata(psy);
	int ret;

	if (!battmgr->service_up)
		return -EAGAIN;

	if (battmgr->variant == QCOM_BATTMGR_SC8280XP ||
	    battmgr->variant == QCOM_BATTMGR_X1E80100)
		ret = qcom_battmgr_bat_sc8280xp_update(battmgr, psp);
	else
		ret = qcom_battmgr_wls_sm8350_update(battmgr, psp);
	if (ret < 0)
		return ret;

	switch (psp) {
	case POWER_SUPPLY_PROP_ONLINE:
		val->intval = battmgr->wireless.online;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		val->intval = battmgr->wireless.voltage_now;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_MAX:
		val->intval = battmgr->wireless.voltage_max;
		break;
	case POWER_SUPPLY_PROP_CURRENT_NOW:
		val->intval = battmgr->wireless.current_now;
		break;
	case POWER_SUPPLY_PROP_CURRENT_MAX:
		val->intval = battmgr->wireless.current_max;
		break;
	default:
		return -EINVAL;
	}

	return 0;
}

static const enum power_supply_property sc8280xp_wls_props[] = {
	POWER_SUPPLY_PROP_ONLINE,
};

static const struct power_supply_desc sc8280xp_wls_psy_desc = {
	.name = "qcom-battmgr-wls",
	.type = POWER_SUPPLY_TYPE_WIRELESS,
	.properties = sc8280xp_wls_props,
	.num_properties = ARRAY_SIZE(sc8280xp_wls_props),
	.get_property = qcom_battmgr_wls_get_property,
};

static const enum power_supply_property sm8350_wls_props[] = {
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_VOLTAGE_MAX,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_CURRENT_MAX,
};

static const struct power_supply_desc sm8350_wls_psy_desc = {
	.name = "qcom-battmgr-wls",
	.type = POWER_SUPPLY_TYPE_WIRELESS,
	.properties = sm8350_wls_props,
	.num_properties = ARRAY_SIZE(sm8350_wls_props),
	.get_property = qcom_battmgr_wls_get_property,
};

static bool qcom_battmgr_uke_publish_late(struct qcom_battmgr *battmgr)
{
	return IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_READY_PUBLICATION) &&
	       battmgr->variant == QCOM_BATTMGR_UKE;
}

static void qcom_battmgr_uke_queue_battery(struct qcom_battmgr *battmgr)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	unsigned long flags;

	if (!qcom_battmgr_uke_publish_late(battmgr) || READ_ONCE(battmgr->bat_psy))
		return;

	spin_lock_irqsave(&tx->lock, flags);
	if (battmgr->service_up && !tx->desynced && !tx->suspended && !tx->removing)
		schedule_work(&battmgr->publish_battery_work);
	spin_unlock_irqrestore(&tx->lock, flags);
}

static bool qcom_battmgr_uke_battery_status_active(struct qcom_battmgr *battmgr)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;

	lockdep_assert_held(&tx->lock);
	/* A queued status can outlive a failed RPC. Wait for transport recovery. */
	return battmgr->service_up && !tx->desynced && !tx->suspended && !tx->removing;
}

static void qcom_battmgr_uke_battery_status_worker(struct work_struct *work)
{
	struct qcom_battmgr *battmgr = container_of(to_delayed_work(work),
						  struct qcom_battmgr, battery_status_work);
	struct power_supply *battery = NULL;
	unsigned long flags;
	u64 now;

	spin_lock_irqsave(&battmgr->transaction.lock, flags);
	if (!battmgr->battery_status_pending ||
	    !qcom_battmgr_uke_battery_status_active(battmgr))
		goto unlock;
	now = get_jiffies_64();
	if (time_before64(now, battmgr->battery_status_deadline)) {
		schedule_delayed_work(&battmgr->battery_status_work,
				      battmgr->battery_status_deadline - now);
		goto unlock;
	}
	battmgr->battery_status_pending = false;
	battery = READ_ONCE(battmgr->bat_psy);
	if (battery)
		battmgr->battery_status_deadline = now +
			msecs_to_jiffies(BATTMGR_UKE_STATUS_PUBLISH_MS);

unlock:
	spin_unlock_irqrestore(&battmgr->transaction.lock, flags);
	if (battery)
		power_supply_refresh_status(battery);
}

static void qcom_battmgr_uke_notify_battery_status(struct qcom_battmgr *battmgr,
						struct power_supply *battery)
{
	unsigned long flags;
	bool report = false;
	u64 now;

	spin_lock_irqsave(&battmgr->transaction.lock, flags);
	if (!qcom_battmgr_uke_battery_status_active(battmgr))
		goto unlock;
	now = get_jiffies_64();
	if (time_before64(now, battmgr->battery_status_deadline)) {
		battmgr->battery_status_pending = true;
		schedule_delayed_work(&battmgr->battery_status_work,
				      battmgr->battery_status_deadline - now);
	} else {
		/* Report the first event immediately and bound the later refresh. */
		battmgr->battery_status_deadline = now +
			msecs_to_jiffies(BATTMGR_UKE_STATUS_PUBLISH_MS);
		battmgr->battery_status_pending = false;
		report = true;
	}

unlock:
	spin_unlock_irqrestore(&battmgr->transaction.lock, flags);
	if (report)
		power_supply_changed(battery);
}

/* The protection cache follows transport events; this worker never sends a SET. */
static void qcom_battmgr_uke_protection_event_worker(struct work_struct *work)
{
	struct qcom_battmgr *battmgr = container_of(work, struct qcom_battmgr,
						  protection_event_work);
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	struct qcom_battmgr_uke_protection observation;
	unsigned long flags;
	bool active;

	mutex_lock(&battmgr->lock);
	spin_lock_irqsave(&tx->lock, flags);
	active = battmgr->service_up && !tx->desynced && !tx->suspended &&
		 !tx->removing;
	spin_unlock_irqrestore(&tx->lock, flags);
	if (active)
		qcom_battmgr_uke_protection_read(battmgr, &observation);
	mutex_unlock(&battmgr->lock);
	/* A failed refresh also changes the validity visible to listeners. */
	if (active)
		sysfs_notify(&battmgr->dev->kobj, NULL, "uke_charge_protection_state");
}

static void qcom_battmgr_uke_queue_protection_event(struct qcom_battmgr *battmgr)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	unsigned long flags;

	if (battmgr->variant != QCOM_BATTMGR_UKE)
		return;
	spin_lock_irqsave(&tx->lock, flags);
	if (battmgr->service_up && !tx->desynced && !tx->suspended && !tx->removing)
		schedule_work(&battmgr->protection_event_work);
	spin_unlock_irqrestore(&tx->lock, flags);
}

static void qcom_battmgr_notification(struct qcom_battmgr *battmgr,
				      const struct qcom_battmgr_message *msg,
				      int len)
{
	size_t payload_len = len - sizeof(struct pmic_glink_hdr);
	struct power_supply *battery;
	unsigned int notification;

	if (payload_len != sizeof(msg->notification)) {
		dev_warn(battmgr->dev, "ignoring notification with invalid length\n");
		return;
	}

	notification = le32_to_cpu(msg->notification);
	if (battmgr->variant == QCOM_BATTMGR_UKE && notification == NOTIF_BAT_STATUS) {
		battery = READ_ONCE(battmgr->bat_psy);
		if (battery) {
			qcom_battmgr_uke_notify_battery_status(battmgr, battery);
			return;
		}
	}
	notification &= 0xff;
	if (battmgr->variant == QCOM_BATTMGR_UKE && notification == 0x50)
		notification = NOTIF_BAT_PROPERTY;
	switch (notification) {
	case NOTIF_BAT_INFO:
		battmgr->info.valid = false;
		fallthrough;
	case NOTIF_BAT_STATUS:
	case NOTIF_BAT_PROPERTY:
	case NOTIF_BAT_CHARGING_STATE:
		battery = READ_ONCE(battmgr->bat_psy);
		if (battery)
			power_supply_changed(battery);
		else
			qcom_battmgr_uke_queue_battery(battmgr);
		break;
	case NOTIF_USB_PROPERTY:
		qcom_battmgr_uke_queue_protection_event(battmgr);
		power_supply_changed(battmgr->usb_psy);
		break;
	case NOTIF_WLS_PROPERTY:
		power_supply_changed(battmgr->wls_psy);
		break;
	default:
		dev_err(battmgr->dev, "unknown notification: %#x\n", notification);
		break;
	}
}

static void qcom_battmgr_sc8280xp_strcpy(char *dest, const char *src)
{
	size_t len = src[0];

	/* Some firmware versions return Pascal-style strings */
	if (len < BATTMGR_STRING_LEN && len == strnlen(src + 1, BATTMGR_STRING_LEN - 1)) {
		memcpy(dest, src + 1, len);
		dest[len] = '\0';
	} else {
		strscpy(dest, src, BATTMGR_STRING_LEN);
	}
}

static unsigned int qcom_battmgr_sc8280xp_parse_technology(const char *chemistry)
{
	if ((!strncmp(chemistry, "LIO", 3)) ||
	    (!strncmp(chemistry, "OOI", 3)))
		return POWER_SUPPLY_TECHNOLOGY_LION;
	if (!strncmp(chemistry, "LIP", 3) ||
	    !strncmp(chemistry, "LiP", 3))
		return POWER_SUPPLY_TECHNOLOGY_LIPO;

	pr_err("Unknown battery technology '%s'\n", chemistry);
	return POWER_SUPPLY_TECHNOLOGY_UNKNOWN;
}

static unsigned int qcom_battmgr_sc8280xp_convert_temp(unsigned int temperature)
{
	return DIV_ROUND_CLOSEST(temperature, 10);
}

/*
 * The charger supplies' online state comes from the battery status response,
 * and the firmware sends no notification of its own when it changes, so
 * announce the change here. A supply that is not registered yet announces its
 * state when it is.
 */
static void qcom_battmgr_sc8280xp_set_online(struct power_supply *psy,
					     bool *online, bool value)
{
	if (*online == value)
		return;

	*online = value;
	if (psy)
		power_supply_changed(psy);
}

static void qcom_battmgr_sc8280xp_callback(struct qcom_battmgr *battmgr,
					   const struct qcom_battmgr_message *resp,
					   size_t len)
{
	unsigned int opcode = le32_to_cpu(resp->hdr.opcode);
	unsigned int power_state;
	unsigned int source;
	unsigned int state;
	size_t payload_len = len - sizeof(struct pmic_glink_hdr);

	if (payload_len < sizeof(__le32)) {
		dev_warn(battmgr->dev, "invalid payload length for %#x: %zd\n",
			 opcode, len);
		return;
	}

	switch (opcode) {
	case BATTMGR_REQUEST_NOTIFICATION:
		battmgr->error = 0;
		break;
	case BATTMGR_BAT_INFO:
		/* some firmware versions report an extra __le32 at the end of the payload */
		if (payload_len != sizeof(resp->info) &&
		    payload_len != (sizeof(resp->info) + sizeof(__le32))) {
			dev_warn(battmgr->dev,
				 "invalid payload length for battery information request: %zd\n",
				 payload_len);
			battmgr->error = -ENODATA;
			return;
		}

		battmgr->unit = le32_to_cpu(resp->info.power_unit);

		battmgr->info.present = true;
		battmgr->info.design_capacity = le32_to_cpu(resp->info.design_capacity) * 1000;
		battmgr->info.last_full_capacity = le32_to_cpu(resp->info.last_full_capacity) * 1000;
		battmgr->info.voltage_max_design = le32_to_cpu(resp->info.design_voltage) * 1000;
		battmgr->info.capacity_low = le32_to_cpu(resp->info.capacity_low) * 1000;
		battmgr->info.cycle_count = le32_to_cpu(resp->info.cycle_count);
		qcom_battmgr_sc8280xp_strcpy(battmgr->info.model_number, resp->info.model_number);
		qcom_battmgr_sc8280xp_strcpy(battmgr->info.serial_number, resp->info.serial_number);
		battmgr->info.technology = qcom_battmgr_sc8280xp_parse_technology(resp->info.battery_chemistry);
		qcom_battmgr_sc8280xp_strcpy(battmgr->info.oem_info, resp->info.oem_info);
		battmgr->info.day = resp->info.day;
		battmgr->info.month = resp->info.month;
		battmgr->info.year = le16_to_cpu(resp->info.year);
		break;
	case BATTMGR_BAT_STATUS:
		if (payload_len != sizeof(resp->status)) {
			dev_warn(battmgr->dev,
				 "invalid payload length for battery status request: %zd\n",
				 payload_len);
			battmgr->error = -ENODATA;
			return;
		}

		battmgr->status.capacity = le32_to_cpu(resp->status.capacity) * 1000;
		battmgr->status.power_now = le32_to_cpu(resp->status.rate) * 1000;
		battmgr->status.voltage_now = le32_to_cpu(resp->status.battery_voltage) * 1000;
		battmgr->status.temperature = qcom_battmgr_sc8280xp_convert_temp(le32_to_cpu(resp->status.temperature));

		state = le32_to_cpu(resp->status.battery_state);
		power_state = le32_to_cpu(resp->status.power_state);
		if (state & BIT(0))
			battmgr->status.status = POWER_SUPPLY_STATUS_DISCHARGING;
		else if (state & BIT(1))
			battmgr->status.status = POWER_SUPPLY_STATUS_CHARGING;
		else if ((power_state & BIT(0)) &&
			 battmgr->info.last_full_capacity &&
			 battmgr->status.capacity >= battmgr->info.last_full_capacity)
			battmgr->status.status = POWER_SUPPLY_STATUS_FULL;
		else
			battmgr->status.status = POWER_SUPPLY_STATUS_NOT_CHARGING;

		source = le32_to_cpu(resp->status.charging_source);
		qcom_battmgr_sc8280xp_set_online(battmgr->ac_psy, &battmgr->ac.online,
						 source == BATTMGR_CHARGING_SOURCE_AC);
		qcom_battmgr_sc8280xp_set_online(battmgr->usb_psy, &battmgr->usb.online,
						 source == BATTMGR_CHARGING_SOURCE_USB);
		qcom_battmgr_sc8280xp_set_online(battmgr->wls_psy, &battmgr->wireless.online,
						 source == BATTMGR_CHARGING_SOURCE_WIRELESS);
		if (battmgr->info.last_full_capacity != 0) {
			/*
			 * 100 * battmgr->status.capacity can overflow a 32bit
			 * unsigned integer. FW readings are in m{W/A}h, which
			 * are multiplied by 1000 converting them to u{W/A}h,
			 * the format the power_supply API expects.
			 * To avoid overflow use the original value for dividend
			 * and convert the divider back to m{W/A}h, which can be
			 * done without any loss of precision.
			 */
			battmgr->status.percent =
				(100 * le32_to_cpu(resp->status.capacity)) /
				(battmgr->info.last_full_capacity / 1000);
		} else {
			/*
			 * Let the sysfs handler know no data is available at
			 * this time.
			 */
			battmgr->status.percent = (unsigned int)-1;
		}
		break;
	case BATTMGR_BAT_DISCHARGE_TIME:
		battmgr->status.discharge_time = le32_to_cpu(resp->time);
		break;
	case BATTMGR_BAT_CHARGE_TIME:
		battmgr->status.charge_time = le32_to_cpu(resp->time);
		break;
	case BATTMGR_CHG_CTRL_LIMIT_EN:
		battmgr->error = 0;
		break;
	default:
		dev_warn(battmgr->dev, "unknown message %#x\n", opcode);
		break;
	}

	complete(&battmgr->ack);
}

static int qcom_battmgr_uke_usb_type(u32 raw)
{
	/* Only the stable legacy standard range is shared. OEM BrickID=9 and
	 * vendor 0x80..0x84 cannot be reinterpreted as modern enum/revision data.
	 * Keep the legacy request unchanged until wire6/wire7 ABI is qualified.
	 */
	return raw <= POWER_SUPPLY_USB_TYPE_PD_PPS ? raw : POWER_SUPPLY_USB_TYPE_UNKNOWN;
}

static int qcom_battmgr_uke_validate(unsigned int property, u32 value)
{
	switch (property) {
	case BATT_PRESENT:
	case BATT_CHG_CTRL_EN:
		return value <= 1 ? 0 : -ENODATA;
	case BATT_CHG_CTRL_START_THR:
	case BATT_CHG_CTRL_END_THR:
		return value <= 100 ? 0 : -ENODATA;
	case BATT_CAPACITY:
		return value <= 10000 ? 0 : -ENODATA;
	case BATT_SOH:
		return value <= 100 ? 0 : -ENODATA;
	case BATT_CYCLE_COUNT:
		return value <= INT_MAX ? 0 : -ENODATA;
	case BATT_TEMP:
		return (s32)value == INT_MIN || (s32)value == INT_MAX ? -ENODATA : 0;
	case BATT_VOLT_OCV:
	case BATT_VOLT_NOW:
	case BATT_VOLT_MAX:
	case BATT_CHG_FULL_DESIGN:
	case BATT_CHG_FULL:
	case BATT_TTF_AVG:
	case BATT_TTE_AVG:
	case BATT_RESISTANCE:
		return value && value <= INT_MAX ? 0 : -ENODATA;
	default:
		return 0;
	}
}

static void qcom_battmgr_sm8350_callback(struct qcom_battmgr *battmgr,
					 const struct qcom_battmgr_message *resp,
					 size_t len)
{
	unsigned int property;
	unsigned int opcode = le32_to_cpu(resp->hdr.opcode);
	size_t payload_len = len - sizeof(struct pmic_glink_hdr);
	unsigned int val;
	s64 counter;

	if (payload_len < sizeof(__le32)) {
		dev_warn(battmgr->dev, "invalid payload length for %#x: %zd\n",
			 opcode, len);
		return;
	}

	switch (opcode) {
	case BATTMGR_BAT_PROPERTY_GET:
		property = le32_to_cpu(resp->intval.property);
		if (battmgr->variant == QCOM_BATTMGR_UKE) {
			int decoded = qcom_battmgr_uke_battery_property(property, false);

			if (decoded < 0) {
				battmgr->error = -ENODATA;
				goto out_complete;
			}
			property = decoded;
		}
		if (property == BATT_MODEL_NAME) {
			if (payload_len != sizeof(resp->strval)) {
				dev_warn(battmgr->dev,
					 "invalid payload length for BATT_MODEL_NAME request: %zd\n",
					 payload_len);
				battmgr->error = -ENODATA;
				return;
			}
		} else {
			if (payload_len != sizeof(resp->intval)) {
				dev_warn(battmgr->dev,
					 "invalid payload length for %#x request: %zd\n",
					 property, payload_len);
				battmgr->error = -ENODATA;
				return;
			}

			battmgr->error = le32_to_cpu(resp->intval.result);
			if (battmgr->variant == QCOM_BATTMGR_UKE && battmgr->error)
				battmgr->error = -EREMOTEIO;
			if (battmgr->error)
				goto out_complete;
		}

		if (battmgr->variant == QCOM_BATTMGR_UKE) {
			if (property == BATT_MODEL_NAME) {
				if (!memchr(resp->strval.model, 0, BATTMGR_STRING_LEN)) {
					battmgr->error = -ENODATA;
					goto out_complete;
				}
			} else {
				battmgr->error = qcom_battmgr_uke_validate(property,
						le32_to_cpu(resp->intval.value));
				if (battmgr->error)
					goto out_complete;
			}
		}
		switch (property) {
		case BATT_STATUS:
			battmgr->status.status = le32_to_cpu(resp->intval.value);
			break;
		case BATT_HEALTH:
			battmgr->status.health = le32_to_cpu(resp->intval.value);
			break;
		case BATT_PRESENT:
			battmgr->info.present = le32_to_cpu(resp->intval.value);
			break;
		case BATT_CHG_TYPE:
			battmgr->info.charge_type = le32_to_cpu(resp->intval.value);
			break;
		case BATT_CAPACITY:
			battmgr->status.percent = le32_to_cpu(resp->intval.value) / 100;
			break;
		case BATT_SOH:
			battmgr->status.soh_percent = le32_to_cpu(resp->intval.value);
			break;
		case BATT_VOLT_OCV:
			battmgr->status.voltage_ocv = le32_to_cpu(resp->intval.value);
			break;
		case BATT_VOLT_NOW:
			battmgr->status.voltage_now = le32_to_cpu(resp->intval.value);
			break;
		case BATT_VOLT_MAX:
			battmgr->info.voltage_max = le32_to_cpu(resp->intval.value);
			break;
		case BATT_CURR_NOW:
			val = le32_to_cpu(resp->intval.value);
			if (battmgr->variant == QCOM_BATTMGR_UKE) {
				/* OEM gauge current is negative while charging; Linux is positive. */
				if ((int)val == INT_MIN) {
					battmgr->error = -ERANGE;
					break;
				}
				val = -(int)val;
			}
			battmgr->status.current_now = val;
			break;
		case BATT_TEMP:
			val = le32_to_cpu(resp->intval.value);
			if (battmgr->variant == QCOM_BATTMGR_UKE)
				battmgr->status.temperature = DIV_ROUND_CLOSEST((s64)(s32)val, 10);
			else
				battmgr->status.temperature = DIV_ROUND_CLOSEST(val, 10);
			break;
		case BATT_TECHNOLOGY:
			battmgr->info.technology = le32_to_cpu(resp->intval.value);
			break;
		case BATT_CHG_COUNTER:
			val = le32_to_cpu(resp->intval.value);
			if (battmgr->variant == QCOM_BATTMGR_UKE) {
				/* Exact Uke firmware reports mAh; the power-supply ABI uses uAh. */
				counter = (s64)(s32)val * 1000;
				if (counter < INT_MIN || counter > INT_MAX) {
					battmgr->error = -ERANGE;
					break;
				}
				val = counter;
			}
			battmgr->info.charge_count = val;
			break;
		case BATT_CYCLE_COUNT:
			battmgr->info.cycle_count = le32_to_cpu(resp->intval.value);
			break;
		case BATT_CHG_FULL_DESIGN:
			battmgr->info.design_capacity = le32_to_cpu(resp->intval.value);
			break;
		case BATT_CHG_FULL:
			battmgr->info.last_full_capacity = le32_to_cpu(resp->intval.value);
			break;
		case BATT_MODEL_NAME:
			strscpy(battmgr->info.model_number, resp->strval.model, BATTMGR_STRING_LEN);
			break;
		case BATT_TTF_AVG:
			battmgr->status.charge_time = le32_to_cpu(resp->intval.value);
			break;
		case BATT_TTE_AVG:
			battmgr->status.discharge_time = le32_to_cpu(resp->intval.value);
			break;
		case BATT_RESISTANCE:
			battmgr->status.resistance = le32_to_cpu(resp->intval.value);
			break;
		case BATT_POWER_NOW:
			battmgr->status.power_now = le32_to_cpu(resp->intval.value);
			break;
		case BATT_CHG_CTRL_START_THR:
			battmgr->info.charge_ctrl_start = le32_to_cpu(resp->intval.value);
			break;
		case BATT_CHG_CTRL_EN:
			battmgr->control.enabled = le32_to_cpu(resp->intval.value);
			break;
		case BATT_CHG_CTRL_END_THR:
			battmgr->info.charge_ctrl_end = le32_to_cpu(resp->intval.value);
			break;
		default:
			dev_warn(battmgr->dev, "unknown property %#x\n", property);
			break;
		}
		break;
	case BATTMGR_USB_PROPERTY_GET:
		property = le32_to_cpu(resp->intval.property);
		if (payload_len != sizeof(resp->intval)) {
			dev_warn(battmgr->dev,
				 "invalid payload length for %#x request: %zd\n",
				 property, payload_len);
			battmgr->error = -ENODATA;
			return;
		}

		battmgr->error = le32_to_cpu(resp->intval.result);
		if (battmgr->variant == QCOM_BATTMGR_UKE && battmgr->error)
			battmgr->error = -EREMOTEIO;
		if (battmgr->error)
			goto out_complete;

		switch (property) {
		case USB_ONLINE:
			if (battmgr->variant == QCOM_BATTMGR_UKE && le32_to_cpu(resp->intval.value) > 1) {
				battmgr->error = -ENODATA;
				goto out_complete;
			}
			battmgr->usb.online = le32_to_cpu(resp->intval.value);
			break;
		case USB_VOLT_NOW:
			battmgr->usb.voltage_now = le32_to_cpu(resp->intval.value);
			break;
		case USB_VOLT_MAX:
			battmgr->usb.voltage_max = le32_to_cpu(resp->intval.value);
			break;
		case USB_CURR_NOW:
			battmgr->usb.current_now = le32_to_cpu(resp->intval.value);
			break;
		case USB_MOISTURE_EN:
		case USB_MOISTURE_STATUS:
			if (battmgr->variant != QCOM_BATTMGR_UKE ||
			    le32_to_cpu(resp->intval.value) > 1) {
				battmgr->error = -ENODATA;
				break;
			}
			if (property == USB_MOISTURE_EN)
				battmgr->usb.moisture_enabled = le32_to_cpu(resp->intval.value);
			else
				battmgr->usb.moisture_status = le32_to_cpu(resp->intval.value);
			break;
		case USB_CURR_MAX:
			battmgr->usb.current_max = le32_to_cpu(resp->intval.value);
			break;
		case USB_INPUT_CURR_LIMIT:
			battmgr->usb.current_limit = le32_to_cpu(resp->intval.value);
			break;
		case USB_ADAP_TYPE:
			if (battmgr->variant == QCOM_BATTMGR_UKE)
				battmgr->usb.adapter_type = le32_to_cpu(resp->intval.value);
			else
				battmgr->usb.usb_type = le32_to_cpu(resp->intval.value);
			break;
		case USB_TYPE:
			if (battmgr->variant == QCOM_BATTMGR_UKE) {
				battmgr->usb.type_raw = le32_to_cpu(resp->intval.value);
				battmgr->usb.usb_type = qcom_battmgr_uke_usb_type(battmgr->usb.type_raw);
				battmgr->usb.type_received_ns = battmgr->transaction.receipt_ns;
				battmgr->usb.type_generation = battmgr->transaction.generation;
				battmgr->usb.type_firmware = battmgr->transaction.firmware_generation;
				battmgr->usb.type_source = battmgr->transaction.source_generation;
			}
			break;
		default:
			dev_warn(battmgr->dev, "unknown property %#x\n", property);
			break;
		}
		break;
	case BATTMGR_WLS_PROPERTY_GET:
		property = le32_to_cpu(resp->intval.property);
		if (payload_len != sizeof(resp->intval)) {
			dev_warn(battmgr->dev,
				 "invalid payload length for %#x request: %zd\n",
				 property, payload_len);
			battmgr->error = -ENODATA;
			return;
		}

		battmgr->error = le32_to_cpu(resp->intval.result);
		if (battmgr->variant == QCOM_BATTMGR_UKE && battmgr->error)
			battmgr->error = -EREMOTEIO;
		if (battmgr->error)
			goto out_complete;

		switch (property) {
		case WLS_ONLINE:
			battmgr->wireless.online = le32_to_cpu(resp->intval.value);
			break;
		case WLS_VOLT_NOW:
			battmgr->wireless.voltage_now = le32_to_cpu(resp->intval.value);
			break;
		case WLS_VOLT_MAX:
			battmgr->wireless.voltage_max = le32_to_cpu(resp->intval.value);
			break;
		case WLS_CURR_NOW:
			battmgr->wireless.current_now = le32_to_cpu(resp->intval.value);
			break;
		case WLS_CURR_MAX:
			battmgr->wireless.current_max = le32_to_cpu(resp->intval.value);
			break;
		default:
			dev_warn(battmgr->dev, "unknown property %#x\n", property);
			break;
		}
		break;
	case BATTMGR_REQUEST_NOTIFICATION:
		break;
	case BATTMGR_USB_PROPERTY_SET:
		if (payload_len != sizeof(resp->intval))
			return;
		battmgr->error = le32_to_cpu(resp->intval.result);
		if (battmgr->variant == QCOM_BATTMGR_UKE && battmgr->error)
			battmgr->error = -EREMOTEIO;
		break;
	case BATTMGR_CHG_CTRL_LIMIT_EN:
		battmgr->error = 0;
		break;
	default:
		dev_warn(battmgr->dev, "unknown message %#x\n", opcode);
		return;
	}

out_complete:
	if (battmgr->variant != QCOM_BATTMGR_UKE)
		complete(&battmgr->ack);
}

static void qcom_battmgr_uke_callback(struct qcom_battmgr *battmgr,
				      const struct qcom_battmgr_message *resp, size_t len)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	u32 opcode = le32_to_cpu(resp->hdr.opcode);
	u32 property, raw;
	size_t expected;
	unsigned long flags;

	if (le32_to_cpu(resp->hdr.owner) != PMIC_GLINK_OWNER_BATTMGR)
		return;
	if (opcode == BATTMGR_NOTIFICATION) {
		if (le32_to_cpu(resp->hdr.type) != PMIC_GLINK_NOTIFY ||
		    len != sizeof(resp->hdr) + sizeof(resp->notification))
			return;
		spin_lock_irqsave(&tx->lock, flags);
		if (!battmgr->service_up || tx->removing || tx->suspended) {
			spin_unlock_irqrestore(&tx->lock, flags);
			return;
		}
		raw = le32_to_cpu(resp->notification) & 0xff;
		tx->settings_generation++;
		if (raw == NOTIF_USB_PROPERTY || raw == NOTIF_BAT_INFO) {
			tx->generation++;
			if (raw == NOTIF_USB_PROPERTY)
				tx->source_generation++;
		}
		spin_unlock_irqrestore(&tx->lock, flags);
		qcom_battmgr_notification(battmgr, resp, len);
		return;
	}
	if (le32_to_cpu(resp->hdr.type) != PMIC_GLINK_REQ_RESP &&
	    !(opcode == BATTMGR_REQUEST_NOTIFICATION &&
	      le32_to_cpu(resp->hdr.type) == PMIC_GLINK_NOTIFY))
		return;

	spin_lock_irqsave(&tx->lock, flags);
	if (!tx->pending || tx->response_len || tx->desynced || tx->removing ||
	    tx->suspended || !battmgr->service_up || opcode != tx->opcode ||
	    time_after_eq(jiffies, tx->deadline))
		goto out;
	if (opcode == BATTMGR_CHG_CTRL_LIMIT_EN) {
		/* The reviewed exact envelope is opaque. Success requires later GETs. */
		/* The one-shot fixed diagnostic only records a bounded opaque reply.
		 * It never qualifies its envelope or clears outcome uncertainty.
		 */
		bool fixed_probe = battmgr->control.preconfigured_apply &&
			battmgr->control.preconfigured_limit_attempted &&
			battmgr->control.preconfigured_generation == tx->generation;
		size_t expected = battmgr->control.ack_bytes;

		if (battmgr->manual_pair.armed)
			expected = sizeof(resp->hdr) + sizeof(resp->intval.property);
		else if (fixed_probe)
			expected = len;
		if (len != expected || len < sizeof(resp->hdr) ||
		    len > sizeof(*resp)) {
			battmgr->error = -EPROTO;
			tx->desynced = true;
		} else if (battmgr->manual_pair.armed && resp->intval.property) {
			battmgr->error = -EREMOTEIO;
		} else {
			memcpy(&tx->response, resp, len);
			tx->response_len = len;
			tx->receipt_ns = ktime_get_boottime_ns();
		}
		complete(&battmgr->ack);
		goto out;
	}
	if (opcode == BATTMGR_REQUEST_NOTIFICATION || opcode == BATTMGR_SHUTDOWN_REQUEST) {
		/* Serialize the reply without interpreting an undocumented payload. */
		if (len > sizeof(*resp)) {
			battmgr->error = -EPROTO;
			tx->desynced = true;
		} else {
			memcpy(&tx->response.hdr, &resp->hdr, sizeof(resp->hdr));
			tx->response_len = sizeof(resp->hdr);
			tx->receipt_ns = ktime_get_boottime_ns();
		}
		complete(&battmgr->ack);
		goto out;
	}
	if (len < sizeof(resp->hdr) + sizeof(resp->intval.property))
		goto out;
	property = le32_to_cpu(resp->intval.property);
	if (property != tx->property)
		goto out;
	if ((tx->mifc_wide || tx->mifc_scalar) && tx->mifc_uncertain)
		goto out;
	if (tx->mifc_wide) {
		if (len != sizeof(struct qcom_battmgr_uke_mifc_message)) {
			tx->mifc_uncertain = true;
			battmgr->error = -EPROTO;
		} else {
			/* A wide SET reply supplies only an envelope acknowledgment. */
			size_t copy = opcode == UKE_INPUT_SUSPEND_GET ? len :
				sizeof(resp->hdr) + sizeof(resp->intval.property);

			memcpy(&tx->response, resp, copy);
			tx->response_len = len;
			tx->receipt_ns = ktime_get_boottime_ns();
		}
		complete(&battmgr->ack);
		goto out;
	}
	expected = sizeof(resp->hdr) + sizeof(resp->intval);
	if (tx->mifc_scalar && len != expected) {
		tx->mifc_uncertain = true;
		battmgr->error = -EPROTO;
		complete(&battmgr->ack);
		goto out;
	}
	if (opcode == BATTMGR_BAT_PROPERTY_GET &&
	    property == (u32)qcom_battmgr_uke_battery_property(BATT_MODEL_NAME, true))
		expected = sizeof(resp->hdr) + sizeof(resp->strval);
	if (len != expected) {
		/* Model-name requests can receive a normal integer error response. */
		if (expected != sizeof(resp->hdr) + sizeof(resp->strval) ||
		    len != sizeof(resp->hdr) + sizeof(resp->intval) ||
		    !le32_to_cpu(resp->intval.result)) {
			battmgr->error = -EPROTO;
			tx->desynced = true;
			complete(&battmgr->ack);
			goto out;
		}
	}
	if (len == sizeof(resp->hdr) + sizeof(resp->intval)) {
		tx->raw_result = le32_to_cpu(resp->intval.result);
		if (tx->raw_result)
			battmgr->error = -EREMOTEIO;
	}
	memcpy(&tx->response, resp, len);
	tx->response_len = len;
	tx->receipt_ns = ktime_get_boottime_ns();
	complete(&battmgr->ack);
out:
	spin_unlock_irqrestore(&tx->lock, flags);
}

static void qcom_battmgr_callback(const void *data, size_t len, void *priv)
{
	const struct pmic_glink_hdr *hdr = data;
	struct qcom_battmgr *battmgr = priv;
	unsigned int opcode;

	if (len < sizeof(*hdr))
		return;
	if (battmgr->variant == QCOM_BATTMGR_UKE) {
		qcom_battmgr_uke_callback(battmgr, data, len);
		return;
	}
	opcode = le32_to_cpu(hdr->opcode);
	/* Xiaomi status extensions are unsolicited, not a reply to our request. */
	if (battmgr->variant == QCOM_BATTMGR_UKE && opcode == 0x50)
		return;

	if (opcode == BATTMGR_NOTIFICATION)
		qcom_battmgr_notification(battmgr, data, len);
	else if (battmgr->variant == QCOM_BATTMGR_SC8280XP ||
		 battmgr->variant == QCOM_BATTMGR_X1E80100)
		qcom_battmgr_sc8280xp_callback(battmgr, data, len);
	else
		qcom_battmgr_sm8350_callback(battmgr, data, len);
}

static bool qcom_battmgr_uke_can_publish(struct qcom_battmgr *battmgr, u32 generation)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;

	lockdep_assert_held(&tx->lock);
	return generation == tx->generation && battmgr->service_up &&
	       !tx->desynced && !tx->suspended && !tx->removing;
}

static const struct attribute_group *uke_battery_groups[];

static void qcom_battmgr_uke_publish_battery(struct work_struct *work)
{
	static const unsigned int properties[] = {
		BATT_CHG_FULL, BATT_CHG_FULL_DESIGN, BATT_VOLT_NOW,
	};
	struct qcom_battmgr *battmgr = container_of(work, struct qcom_battmgr,
						  publish_battery_work);
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	struct power_supply_config config = {
		.drv_data = battmgr,
		.fwnode = dev_fwnode(battmgr->dev),
		.attr_grp = uke_battery_groups,
	};
	const struct power_supply_desc *desc = &sm8350_bat_psy_desc;
	struct power_supply *battery;
	unsigned long flags;
	unsigned int i;
	u32 generation;
	bool ready;
	int ret;

	if (READ_ONCE(battmgr->bat_psy))
		return;

	/* Validate an actual, coherent identity before coldplug readers see it. */
	mutex_lock(&battmgr->lock);
	generation = qcom_battmgr_uke_generation(battmgr);
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET,
					  BATT_PRESENT, 0);
	if (!ret && battmgr->info.present) {
		for (i = 0; i < ARRAY_SIZE(properties); i++) {
			ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET,
							  properties[i], 0);
			if (ret)
				break;
		}
	}
	spin_lock_irqsave(&tx->lock, flags);
	ready = !ret && qcom_battmgr_uke_can_publish(battmgr, generation);
	spin_unlock_irqrestore(&tx->lock, flags);
	mutex_unlock(&battmgr->lock);
	if (!ready)
		return;

	if (IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_THRESHOLDS))
		desc = &uke_control_bat_psy_desc;
	/* Registration can cause a property read. Do not hold the request lock. */
	battery = power_supply_register(battmgr->dev, desc, &config);
	if (IS_ERR(battery)) {
		dev_err_ratelimited(battmgr->dev, "Cannot publish Uke battery: %ld\n",
				    PTR_ERR(battery));
		return;
	}

	spin_lock_irqsave(&tx->lock, flags);
	ready = qcom_battmgr_uke_can_publish(battmgr, generation);
	if (ready)
		WRITE_ONCE(battmgr->bat_psy, battery);
	spin_unlock_irqrestore(&tx->lock, flags);
	if (!ready)
		power_supply_unregister(battery);
}

static bool qcom_battmgr_uke_replacement_session(struct qcom_battmgr *battmgr)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;

	lockdep_assert_held(&tx->lock);
	/* Service-up or a Linux driver rebind alone cannot drain untagged replies. */
	return tx->request_session.endpoint && tx->request_session.charger &&
	       tx->ready_session.endpoint && tx->ready_session.charger &&
	       tx->ready_session.endpoint != tx->request_session.endpoint &&
	       tx->ready_session.charger != tx->request_session.charger;
}

static bool qcom_battmgr_uke_recover_session(struct qcom_battmgr *battmgr)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	unsigned long flags;
	bool recovered = false;

	lockdep_assert_held(&battmgr->lock);
	spin_lock_irqsave(&tx->lock, flags);
	/* The old waiter has released the request lock before its slot can reopen. */
	if (tx->desynced && !tx->pending && battmgr->service_up &&
	    !tx->suspended && !tx->removing &&
	    qcom_battmgr_uke_replacement_session(battmgr)) {
		tx->desynced = false;
		tx->response_len = 0;
		tx->raw_result = 0;
		battmgr->error = 0;
		battmgr->control.invalidation_ns = ktime_get_boottime_ns();
		recovered = true;
	}
	spin_unlock_irqrestore(&tx->lock, flags);
	return recovered;
}

static void qcom_battmgr_enable_worker(struct work_struct *work)
{
	struct qcom_battmgr *battmgr = container_of(work, struct qcom_battmgr, enable_work);
	struct qcom_battmgr_enable_request req = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_NOTIFY),
		.hdr.opcode = cpu_to_le32(BATTMGR_REQUEST_NOTIFICATION),
	};
	struct power_supply *battery;
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	unsigned long flags;
	u32 firmware = 0;
	bool recovered = false;
	int ret;

	mutex_lock(&battmgr->lock);
	if (battmgr->variant == QCOM_BATTMGR_UKE) {
		recovered = qcom_battmgr_uke_recover_session(battmgr);
		spin_lock_irqsave(&tx->lock, flags);
		firmware = tx->firmware_generation;
		spin_unlock_irqrestore(&tx->lock, flags);
	}
	ret = qcom_battmgr_request(battmgr, &req, sizeof(req));
	mutex_unlock(&battmgr->lock);
	if (ret)
		dev_err(battmgr->dev, "failed to request power notifications\n");
	else {
		if (battmgr->variant == QCOM_BATTMGR_UKE) {
			bool active;

			/* A fast down/up can replace the service after the ACK.
			 * Let the new enable work announce that session. A USB
			 * source change alone does not replace the service.
			 */
			spin_lock_irqsave(&tx->lock, flags);
			active = qcom_battmgr_uke_battery_status_active(battmgr) &&
				 tx->firmware_generation == firmware;
			spin_unlock_irqrestore(&tx->lock, flags);
			if (!active)
				return;
		}
		qcom_battmgr_uke_queue_battery(battmgr);
		/* Published supplies can outlive GLINK teardown and resume. */
		if (battmgr->variant == QCOM_BATTMGR_UKE &&
		    READ_ONCE(battmgr->service_up)) {
			power_supply_changed(battmgr->usb_psy);
			battery = READ_ONCE(battmgr->bat_psy);
			if (battery)
				power_supply_changed(battery);
		}
		if (recovered)
			dev_info(battmgr->dev, "restored charger RPC after PMIC transport replacement\n");
		qcom_battmgr_uke_queue_protection_event(battmgr);
	}
}

static void qcom_battmgr_pdr_notify(void *priv, int state)
{
	struct qcom_battmgr *battmgr = priv;

	if (battmgr->variant == QCOM_BATTMGR_UKE) {
		struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
		unsigned long flags;
		bool up = state == SERVREG_SERVICE_STATE_UP;
		bool wake_initial;

		spin_lock_irqsave(&tx->lock, flags);
		if (battmgr->service_up != up) {
			battmgr->control.invalidation_ns = ktime_get_boottime_ns();
			tx->generation++;
			tx->firmware_generation++;
			tx->source_generation++;
			battmgr->battery_status_deadline = 0;
		}
		WRITE_ONCE(battmgr->service_up, up);
		if (up)
			tx->ready_session = pmic_glink_client_session(battmgr->client);
		wake_initial = up && !battmgr->initial_service_done;
		if (wake_initial)
			smp_store_release(&battmgr->initial_service_done, true);
		if (!up && tx->pending) {
			battmgr->error = -ECONNRESET;
			tx->desynced = true;
			complete(&battmgr->ack);
		}
		if (up && !tx->suspended && !tx->removing &&
		    (!tx->desynced || qcom_battmgr_uke_replacement_session(battmgr))) {
			schedule_work(&battmgr->enable_work);
			if (battmgr->battery_status_pending)
				mod_delayed_work(system_wq, &battmgr->battery_status_work, 0);
		}
		spin_unlock_irqrestore(&tx->lock, flags);
		if (wake_initial)
			wake_up_all(&battmgr->initial_service_wait);
		return;
	}
	if (state == SERVREG_SERVICE_STATE_UP) {
		battmgr->service_up = true;
		schedule_work(&battmgr->enable_work);
	} else {
		battmgr->service_up = false;
	}
}

static int qcom_battmgr_uke_charge_screen_changed(struct notifier_block *nb,
						 unsigned long state, void *data)
{
	struct qcom_battmgr *battmgr = container_of(nb, struct qcom_battmgr,
						  charge_screen_nb);
	const struct uke_o82_charge_screen_event *event = data;
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	unsigned long flags;

	spin_lock_irqsave(&tx->lock, flags);
	if (tx->removing) {
		spin_unlock_irqrestore(&tx->lock, flags);
		return NOTIFY_DONE;
	}
	battmgr->charge_screen = *event;
	spin_unlock_irqrestore(&tx->lock, flags);
	sysfs_notify(&battmgr->dev->kobj, NULL, "uke_charge_screen");
	return NOTIFY_OK;
}

static ssize_t uke_charge_screen_show(struct device *dev,
				      struct device_attribute *attr, char *buf)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	struct uke_o82_charge_screen_event event;
	unsigned long flags;

	spin_lock_irqsave(&battmgr->transaction.lock, flags);
	event = battmgr->charge_screen;
	spin_unlock_irqrestore(&battmgr->transaction.lock, flags);
	return sysfs_emit(buf, "1 %u %llu %llu\n", event.state,
			  event.sequence, event.changed_ns);
}
static DEVICE_ATTR_RO(uke_charge_screen);

static ssize_t uke_battmgr_state_show(struct device *dev,
				    struct device_attribute *attr, char *buf)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	unsigned long flags;
	ssize_t len;

	spin_lock_irqsave(&tx->lock, flags);
	len = sysfs_emit(buf, "1 %u %u %u %u %u %u %u %d %u %llu %llu\n",
			tx->generation, tx->firmware_generation, tx->source_generation,
			battmgr->service_up, tx->desynced, tx->suspended, tx->removing,
			battmgr->error, tx->raw_result, tx->receipt_ns, tx->instance_ns);
	spin_unlock_irqrestore(&tx->lock, flags);
	return len;
}
static DEVICE_ATTR_RO(uke_battmgr_state);

static ssize_t uke_usb_source_state_show(struct device *dev,
					struct device_attribute *attr, char *buf)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	unsigned long flags;
	bool valid;
	ssize_t len;

	spin_lock_irqsave(&tx->lock, flags);
	valid = battmgr->usb.type_received_ns && battmgr->service_up &&
		!tx->desynced && !tx->suspended && !tx->removing &&
		battmgr->usb.type_generation == tx->generation &&
		battmgr->usb.type_firmware == tx->firmware_generation &&
		battmgr->usb.type_source == tx->source_generation;
	len = sysfs_emit(buf, "1 %llu %u %u %u %u %u %u %llu %u %u %u\n",
		tx->instance_ns, tx->generation, tx->firmware_generation, tx->source_generation,
		valid, battmgr->usb.type_raw, battmgr->usb.usb_type, battmgr->usb.type_received_ns,
		battmgr->usb.type_generation, battmgr->usb.type_firmware, battmgr->usb.type_source);
	spin_unlock_irqrestore(&tx->lock, flags);
	return len;
}
static DEVICE_ATTR_RO(uke_usb_source_state);

#if IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_OEM_STATUS)
struct uke_oem_status_attribute {
	struct device_attribute attr;
	u32 opcode;
	u32 property;
	bool signed_value;
};

static int qcom_battmgr_uke_status_read(struct qcom_battmgr *battmgr,
					const struct qcom_battmgr_uke_observation *obs,
					u32 opcode, u32 property, u32 *value)
{
	struct qcom_battmgr_property_request request = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.hdr.opcode = cpu_to_le32(opcode),
		.property = cpu_to_le32(property),
	};
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	unsigned long flags;
	u32 generation, raw;
	int ret;

	lockdep_assert_held(&battmgr->lock);
	generation = obs ? obs->generation : qcom_battmgr_uke_generation(battmgr);
	if (obs)
		ret = qcom_battmgr_uke_request(battmgr, &request, sizeof(request), false, obs);
	else if (opcode == BATTMGR_BAT_PROPERTY_GET && property == UKE_BATT_FCC_WIRE)
		ret = qcom_battmgr_uke_request(battmgr, &request, sizeof(request), true, NULL);
	else
		ret = qcom_battmgr_request(battmgr, &request, sizeof(request));
	if (!ret) {
		spin_lock_irqsave(&tx->lock, flags);
		if (obs)
			ret = qcom_battmgr_uke_observation_check(battmgr, obs);
		else if (!qcom_battmgr_uke_can_publish(battmgr, generation))
			ret = -EAGAIN;
		raw = le32_to_cpu(tx->response.intval.value);
		if (!ret && obs && raw > 1 &&
		    ((opcode == BATTMGR_USB_PROPERTY_GET && property == USB_ONLINE) ||
		     (opcode == BATTMGR_WLS_PROPERTY_GET && property == WLS_ONLINE)))
			ret = -ENODATA;
		if (!ret)
			*value = raw;
		spin_unlock_irqrestore(&tx->lock, flags);
	}
	return ret;
}

static int qcom_battmgr_uke_oem_status_read(struct qcom_battmgr *battmgr,
					    u32 opcode, u32 property, u32 *value)
{
	return qcom_battmgr_uke_status_read(battmgr, NULL, opcode, property, value);
}

#define UKE_XM_REAL_TYPE_PD	6
#define UKE_XM_REAL_TYPE_PD_PPS	8
#define UKE_XM_PD_SINK_READY	32
#define UKE_XM_UVDM_CONNECT	9
#define UKE_XM_MIFC_SVID		0x2717
#define UKE_XM_MIFC_SEED_READY		3
#define UKE_XM_MIFC_CHALLENGE_READY	4
#define UKE_XM_MIFC_REPLY_READY		5

/* A single lease is owned by the bound OEM authenticator bridge. */
struct qcom_battmgr_uke_mifc_lease {
	u64 instance;
	u64 result_receipt_ns;
	u32 proof_adapter_id;
	u32 firmware;
	u32 source;
	unsigned long deadline;
	enum qcom_battmgr_uke_mifc_step next;
	enum qcom_battmgr_uke_mifc_scalar_step next_scalar;
	bool verifying;
	bool query_pending;
	bool challenge_sent;
	bool proof_read;
	bool result_sent;
};

static int qcom_battmgr_uke_mifc_link(struct qcom_battmgr *battmgr,
				      const struct qcom_battmgr_uke_mifc_lease *lease,
				      struct qcom_battmgr_uke_observation *observation, u32 *uvdm)
{
	u32 online, svid, pdo2, pd_state;
	int ret;

	*observation = qcom_battmgr_uke_observation_begin(battmgr, UKE_OBSERVE_MIFC);
	if (!lease->instance || observation->instance != lease->instance ||
	    observation->firmware != lease->firmware || observation->source != lease->source)
		return -ESTALE;
	if (time_after_eq(jiffies, lease->deadline))
		return -ETIMEDOUT;
	if (time_before(lease->deadline, observation->deadline))
		observation->deadline = lease->deadline;

	ret = qcom_battmgr_uke_status_read(battmgr, observation, BATTMGR_USB_PROPERTY_GET,
					   USB_ONLINE, &online);
	if (ret)
		return ret;
	if (online != 1)
		return -ENOLINK;
	ret = qcom_battmgr_uke_status_read(battmgr, observation, UKE_INPUT_SUSPEND_GET,
					   UKE_XM_PD_CURRENT_STATE, &pd_state);
	if (ret)
		return ret;
	ret = qcom_battmgr_uke_status_read(battmgr, observation, UKE_INPUT_SUSPEND_GET,
					   UKE_XM_PD_PDO2, &pdo2);
	if (ret)
		return ret;
	if (pd_state != UKE_XM_PD_SINK_READY || !pdo2)
		return -EACCES;
	ret = qcom_battmgr_uke_status_read(battmgr, observation, UKE_INPUT_SUSPEND_GET,
					   UKE_XM_ADAPTER_SVID, &svid);
	if (ret)
		return ret;
	if (svid != UKE_XM_MIFC_SVID)
		return -EACCES;

	ret = qcom_battmgr_uke_status_read(battmgr, observation, UKE_INPUT_SUSPEND_GET,
					   UKE_XM_UVDM_STATE, uvdm);
	if (!ret)
		observation->mifc_online = true;
	return ret;
}

static void qcom_battmgr_uke_mifc_close_writes(struct qcom_battmgr_uke_mifc_lease *lease)
{
	lease->next = UKE_MIFC_NO_STEP;
	lease->next_scalar = UKE_MIFC_SCALAR_NONE;
	lease->query_pending = false;
	lease->challenge_sent = false;
	lease->proof_read = false;
	lease->proof_adapter_id = 0;
}

/* Bind the OEM verifier's proof and positive verdict to the same adapter. */
static int qcom_battmgr_uke_mifc_check_id(struct qcom_battmgr *battmgr,
					  struct qcom_battmgr_uke_mifc_lease *lease,
					  const struct qcom_battmgr_uke_observation *obs)
{
	u32 id;
	int ret;

	ret = qcom_battmgr_uke_status_read(battmgr, obs, UKE_INPUT_SUSPEND_GET,
					   UKE_XM_ADAPTER_ID, &id);
	if (ret)
		return ret;
	if (!id || id == U32_MAX)
		return -ENODATA;
	if (lease->proof_read && lease->proof_adapter_id != id)
		return -ESTALE;
	lease->proof_adapter_id = id;
	return 0;
}

static int qcom_battmgr_uke_mifc_initial_status(struct qcom_battmgr *battmgr,
						const struct qcom_battmgr_uke_observation *obs)
{
	u32 pack, verified, verify_cache;
	int ret;

	ret = qcom_battmgr_uke_status_read(battmgr, obs, UKE_INPUT_SUSPEND_GET,
					   UKE_XM_PACK_AUTHENTIC, &pack);
	if (ret)
		return ret;
	ret = qcom_battmgr_uke_status_read(battmgr, obs, UKE_INPUT_SUSPEND_GET,
					   UKE_XM_PD_VERIFIED, &verified);
	if (ret)
		return ret;
	ret = qcom_battmgr_uke_status_read(battmgr, obs, UKE_INPUT_SUSPEND_GET,
					   UKE_XM_PD_VERIFY_PROCESS, &verify_cache);
	if (ret)
		return ret;

	/* An existing cached policy is outside a new verification lease. */
	return pack == 1 && !verified && !verify_cache ? 0 : -EACCES;
}

static __maybe_unused int
qcom_battmgr_uke_mifc_command(struct qcom_battmgr *battmgr,
			      struct qcom_battmgr_uke_mifc_lease *lease,
			      enum qcom_battmgr_uke_mifc_scalar_step step)
{
	struct qcom_battmgr_property_request request = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.hdr.opcode = cpu_to_le32(UKE_INPUT_SUSPEND_SET),
	};
	struct qcom_battmgr_uke_observation obs;
	u32 property = qcom_battmgr_uke_mifc_query_property(step);
	u32 uvdm, authentic;
	bool peer_result = step == UKE_MIFC_REJECT_PEER || step == UKE_MIFC_ACCEPT_PEER;
	int ret;

	lockdep_assert_held(&battmgr->lock);
	if (property) {
		if (!lease->verifying || lease->query_pending || lease->next_scalar != step)
			return -EACCES;
		request.property = cpu_to_le32(property);
	} else if (step == UKE_MIFC_VERIFY_START) {
		if (lease->verifying || lease->next_scalar != step)
			return -EACCES;
		request.property = cpu_to_le32(UKE_XM_PD_VERIFY_PROCESS);
		request.value = cpu_to_le32(1);
	} else if (peer_result) {
		if (!lease->verifying || !lease->challenge_sent || lease->result_sent ||
		    (step == UKE_MIFC_ACCEPT_PEER && !lease->proof_read))
			return -EACCES;
		request.property = cpu_to_le32(UKE_XM_MIFC_PEER_RESULT);
		request.value = cpu_to_le32(step == UKE_MIFC_ACCEPT_PEER);
	} else if (step == UKE_MIFC_VERIFY_STOP) {
		if (!lease->verifying)
			return -EACCES;
		request.property = cpu_to_le32(UKE_XM_PD_VERIFY_PROCESS);
	} else {
		return -EACCES;
	}

	ret = qcom_battmgr_uke_mifc_link(battmgr, lease, &obs, &uvdm);
	if (ret)
		goto retire;
	if (step == UKE_MIFC_VERIFY_START) {
		if (uvdm != UKE_XM_UVDM_CONNECT) {
			ret = -EACCES;
			goto retire;
		}
		ret = qcom_battmgr_uke_mifc_initial_status(battmgr, &obs);
		if (ret)
			goto retire;
	} else if (step == UKE_MIFC_ACCEPT_PEER) {
		if (uvdm != UKE_XM_MIFC_REPLY_READY) {
			ret = -ESTALE;
			goto retire;
		}
		ret = qcom_battmgr_uke_mifc_check_id(battmgr, lease, &obs);
		if (ret)
			goto retire;
		ret = qcom_battmgr_uke_status_read(battmgr, &obs, UKE_INPUT_SUSPEND_GET,
						   UKE_XM_PACK_AUTHENTIC, &authentic);
		if (ret)
			goto retire;
		if (authentic != 1) {
			ret = -EACCES;
			goto retire;
		}
	}
	obs.kind = UKE_OBSERVE_MIFC_SCALAR;
	obs.scalar_step = step;
	ret = qcom_battmgr_uke_request(battmgr, &request, sizeof(request), false, &obs);
	if (ret)
		goto retire;

	if (property) {
		lease->query_pending = true;
	} else if (step == UKE_MIFC_VERIFY_START) {
		lease->verifying = true;
		lease->next_scalar = UKE_MIFC_QUERY_VERSION;
	} else if (peer_result) {
		/* Completion of this request only records dispatch to firmware. */
		lease->result_sent = true;
		lease->result_receipt_ns = READ_ONCE(battmgr->transaction.receipt_ns);
		qcom_battmgr_uke_mifc_close_writes(lease);
	} else {
		/* This ACK covers local dispatch. It supplies no peer-idle proof. */
		lease->verifying = false;
		qcom_battmgr_uke_mifc_close_writes(lease);
	}
	return 0;

retire:
	qcom_battmgr_uke_mifc_close_writes(lease);
	return ret;
}

static __maybe_unused int
qcom_battmgr_uke_mifc_read_metadata(struct qcom_battmgr *battmgr,
				    struct qcom_battmgr_uke_mifc_lease *lease, u32 *value)
{
	struct qcom_battmgr_uke_observation obs;
	enum qcom_battmgr_uke_mifc_scalar_step step = lease->next_scalar;
	u32 property = qcom_battmgr_uke_mifc_query_property(step);
	u32 uvdm;
	int ret;

	lockdep_assert_held(&battmgr->lock);
	*value = 0;
	if (!lease->verifying || !lease->query_pending || !property)
		return -EACCES;

	ret = qcom_battmgr_uke_mifc_link(battmgr, lease, &obs, &uvdm);
	if (ret)
		goto retire;
	if (uvdm == UKE_XM_UVDM_CONNECT ||
	    (step > UKE_MIFC_QUERY_VERSION && uvdm == step - 1))
		return -EAGAIN;
	if (uvdm != step) {
		ret = -ESTALE;
		goto retire;
	}

	obs.kind = UKE_OBSERVE_MIFC_SCALAR;
	obs.scalar_step = step;
	ret = qcom_battmgr_uke_status_read(battmgr, &obs, UKE_INPUT_SUSPEND_GET, property, value);
	if (ret)
		goto retire;
	lease->query_pending = false;
	switch (step) {
	case UKE_MIFC_QUERY_VERSION:
		lease->next_scalar = UKE_MIFC_QUERY_VOLTAGE;
		break;
	case UKE_MIFC_QUERY_VOLTAGE:
		lease->next_scalar = UKE_MIFC_QUERY_TEMPERATURE;
		break;
	default:
		lease->next_scalar = UKE_MIFC_SCALAR_NONE;
		lease->next = UKE_MIFC_WRITE_SEED;
		break;
	}
	return 0;

retire:
	qcom_battmgr_uke_mifc_close_writes(lease);
	return ret;
}

static __maybe_unused int
qcom_battmgr_uke_mifc_exchange(struct qcom_battmgr *battmgr,
			       struct qcom_battmgr_uke_mifc_lease *lease,
			       enum qcom_battmgr_uke_mifc_step step,
			       const struct qcom_battmgr_uke_mifc_payload *input,
			       struct qcom_battmgr_uke_mifc_payload *reply)
{
	struct qcom_battmgr_uke_mifc_message request = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
	};
	struct qcom_battmgr_uke_observation observation;
	u32 uvdm, expected;
	int ret;

	lockdep_assert_held(&battmgr->lock);
	if (reply)
		memset(reply, 0, sizeof(*reply));
	if (step < UKE_MIFC_WRITE_SEED || step > UKE_MIFC_READ_REPLY ||
	    !lease->verifying || lease->next != step ||
	    (step == UKE_MIFC_READ_REPLY ? input || !reply : !input || reply))
		return -EACCES;

	ret = qcom_battmgr_uke_mifc_link(battmgr, lease, &observation, &uvdm);
	if (ret)
		goto retire;

	switch (step) {
	case UKE_MIFC_WRITE_SEED:
		expected = UKE_XM_MIFC_SEED_READY;
		request.hdr.opcode = cpu_to_le32(UKE_INPUT_SUSPEND_SET);
		request.property = cpu_to_le32(UKE_XM_MIFC_SEED);
		break;
	case UKE_MIFC_WRITE_CHALLENGE:
		expected = UKE_XM_MIFC_CHALLENGE_READY;
		request.hdr.opcode = cpu_to_le32(UKE_INPUT_SUSPEND_SET);
		request.property = cpu_to_le32(UKE_XM_MIFC_AUTHENTICATION);
		break;
	case UKE_MIFC_READ_REPLY:
		expected = UKE_XM_MIFC_REPLY_READY;
		request.hdr.opcode = cpu_to_le32(UKE_INPUT_SUSPEND_GET);
		request.property = cpu_to_le32(UKE_XM_MIFC_AUTHENTICATION);
		break;
	default:
		ret = -EACCES;
		goto retire;
	}

	if (uvdm != expected) {
		/* The original program may still be waiting for its peer. */
		if (uvdm == expected - 1)
			return -EAGAIN;
		ret = -ESTALE;
		goto retire;
	}
	if (input)
		qcom_battmgr_uke_mifc_swap_words(&request.payload, input);
	observation.kind = UKE_OBSERVE_MIFC_WIDE;
	observation.mifc_online = true;
	observation.mifc_step = step;
	observation.mifc_reply = reply;
	ret = qcom_battmgr_uke_request(battmgr, &request, sizeof(request), false, &observation);
	memzero_explicit(&request.payload, sizeof(request.payload));
	if (ret)
		goto retire;

	switch (step) {
	case UKE_MIFC_WRITE_SEED:
		lease->next = UKE_MIFC_WRITE_CHALLENGE;
		break;
	case UKE_MIFC_WRITE_CHALLENGE:
		lease->challenge_sent = true;
		lease->next = UKE_MIFC_READ_REPLY;
		break;
	default:
		observation.kind = UKE_OBSERVE_MIFC;
		observation.mifc_reply = NULL;
		ret = qcom_battmgr_uke_mifc_check_id(battmgr, lease, &observation);
		if (ret) {
			memzero_explicit(reply, sizeof(*reply));
			goto retire;
		}
		lease->proof_read = true;
		lease->next = UKE_MIFC_NO_STEP;
		break;
	}
	return 0;

retire:
	qcom_battmgr_uke_mifc_close_writes(lease);
	return ret;
}

#if IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_MIFC_BROKER)
#define UKE_MI_FC2_SESSION_SECONDS	30

struct qcom_battmgr_uke_mifc_broker {
	struct kref ref;
	struct miscdevice misc;
	/* Serializes the live provider and the single open-file lease. */
	struct mutex lock;
	struct qcom_battmgr *battmgr;
	struct pid *owner;
	struct qcom_battmgr_uke_mifc_lease lease;
	struct device *attempted_partner;
};

static_assert(sizeof(struct uke_mi_fc2_request) == 48);
static_assert(sizeof(struct uke_mi_fc2_peer_times) == UKE_MI_FC2_DATA_SIZE);
static_assert(UKE_MI_FC2_DATA_SIZE == UKE_MIFC_PAYLOAD_SIZE);

static void qcom_battmgr_uke_mifc_broker_free(struct kref *ref)
{
	struct qcom_battmgr_uke_mifc_broker *broker =
		container_of(ref, struct qcom_battmgr_uke_mifc_broker, ref);

	kfree(broker);
}

static int qcom_battmgr_uke_mifc_broker_open(struct inode *inode, struct file *file)
{
	struct qcom_battmgr_uke_mifc_broker *broker =
		container_of(file->private_data, struct qcom_battmgr_uke_mifc_broker, misc);

	if (!capable(CAP_SYS_ADMIN))
		return -EACCES;
	guard(mutex)(&broker->lock);
	if (!broker->battmgr)
		return -ENODEV;
	if (broker->owner)
		return -EBUSY;
	broker->owner = get_task_pid(current, PIDTYPE_TGID);
	kref_get(&broker->ref);
	file->private_data = broker;
	return nonseekable_open(inode, file);
}

static int qcom_battmgr_uke_mifc_broker_release(struct inode *inode, struct file *file)
{
	struct qcom_battmgr_uke_mifc_broker *broker = file->private_data;

	scoped_guard(mutex, &broker->lock) {
		put_pid(broker->owner);
		broker->owner = NULL;
		memset(&broker->lease, 0, sizeof(broker->lease));
	}
	kref_put(&broker->ref, qcom_battmgr_uke_mifc_broker_free);
	return 0;
}

static bool qcom_battmgr_uke_mifc_broker_request_valid(const struct uke_mi_fc2_request *request)
{
	if (request->version != UKE_MI_FC2_VERSION || request->value || request->reserved)
		return false;
	if (request->operation < UKE_MI_FC2_START || request->operation > UKE_MI_FC2_OBSERVE_PEER)
		return false;
	if (request->operation == UKE_MI_FC2_START) {
		if (!request->epoch.instance || !request->epoch.firmware || !request->epoch.source)
			return false;
	} else if (request->epoch.instance || request->epoch.firmware || request->epoch.source) {
		return false;
	}

	switch (request->operation) {
	case UKE_MI_FC2_SEED:
	case UKE_MI_FC2_CHALLENGE:
		return true;
	default:
		return !memchr_inv(request->data, 0, sizeof(request->data));
	}
}

static struct device *qcom_battmgr_uke_mifc_partner(struct qcom_battmgr *battmgr)
{
	struct device *parent = battmgr->dev->parent;
	struct device *ucsi, *port, *partner;

	if (!parent)
		return NULL;
	/* The Uke PMIC GLINK provider has one wired USB-C connector. */
	ucsi = device_find_child_by_name(parent, "pmic_glink.ucsi.0");
	if (!ucsi)
		return NULL;
	port = device_find_child_by_name(ucsi, "port0");
	put_device(ucsi);
	if (!port)
		return NULL;
	partner = device_find_child_by_name(port, "port0-partner");
	put_device(port);
	return partner;
}

static int qcom_battmgr_uke_mifc_broker_start(struct qcom_battmgr_uke_mifc_broker *broker,
					      const struct uke_mi_fc2_epoch *epoch)
{
	struct qcom_battmgr *battmgr = broker->battmgr;
	struct qcom_battmgr_uke_observation obs;
	struct device *partner;
	int ret;

	partner = qcom_battmgr_uke_mifc_partner(battmgr);
	if (!partner)
		return -ENOLINK;
	/* USB property changes and local stop ACKs do not replace a partner. */
	if (partner == broker->attempted_partner) {
		ret = -EBUSY;
		goto out_put;
	}
	obs = qcom_battmgr_uke_observation_begin(battmgr, UKE_OBSERVE_MIFC);
	if (epoch->instance != obs.instance || epoch->firmware != obs.firmware ||
	    epoch->source != obs.source || !device_is_registered(partner)) {
		ret = -ESTALE;
		goto out_put;
	}

	broker->lease = (struct qcom_battmgr_uke_mifc_lease) {
		.instance = epoch->instance,
		.firmware = epoch->firmware,
		.source = epoch->source,
		.deadline = jiffies + UKE_MI_FC2_SESSION_SECONDS * HZ,
		.next_scalar = UKE_MIFC_VERIFY_START,
	};
	ret = qcom_battmgr_uke_mifc_command(battmgr, &broker->lease, UKE_MIFC_VERIFY_START);
	if (!ret) {
		put_device(broker->attempted_partner);
		broker->attempted_partner = partner;
		return 0;
	}

out_put:
	put_device(partner);
	return ret;
}

static int qcom_battmgr_uke_mifc_observe_peer(struct qcom_battmgr *battmgr,
					      const struct qcom_battmgr_uke_mifc_lease *lease,
					      struct uke_mi_fc2_request *request)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	struct qcom_battmgr_uke_observation obs;
	struct uke_mi_fc2_peer_times times;
	unsigned long flags;
	u32 phase;
	int ret;

	if (!lease->verifying || !lease->result_sent || !lease->result_receipt_ns)
		return -EACCES;

	ret = qcom_battmgr_uke_mifc_link(battmgr, lease, &obs, &phase);
	if (ret)
		return ret;
	if (!phase || phase > UKE_XM_UVDM_CONNECT)
		return -ENODATA;

	times.dispatch_ack_ns = lease->result_receipt_ns;
	spin_lock_irqsave(&tx->lock, flags);
	ret = qcom_battmgr_uke_observation_check(battmgr, &obs);
	times.phase_read_ns = tx->receipt_ns;
	spin_unlock_irqrestore(&tx->lock, flags);
	if (ret)
		return ret;
	if (times.phase_read_ns <= times.dispatch_ack_ns)
		return -EAGAIN;

	request->epoch.instance = obs.instance;
	request->epoch.firmware = obs.firmware;
	request->epoch.source = obs.source;
	request->value = phase;
	memcpy(request->data, &times, sizeof(times));
	return 0;
}

static int qcom_battmgr_uke_mifc_broker_exchange(struct qcom_battmgr_uke_mifc_broker *broker,
						 struct uke_mi_fc2_request *request)
{
	struct qcom_battmgr_uke_mifc_payload payload;
	struct qcom_battmgr *battmgr = broker->battmgr;
	struct qcom_battmgr_uke_mifc_lease *lease = &broker->lease;
	enum qcom_battmgr_uke_mifc_scalar_step scalar;
	enum qcom_battmgr_uke_mifc_step phase;
	int ret;

	guard(mutex)(&battmgr->lock);
	if (request->operation == UKE_MI_FC2_START)
		return qcom_battmgr_uke_mifc_broker_start(broker, &request->epoch);
	if (broker->attempted_partner && !device_is_registered(broker->attempted_partner))
		return -ESTALE;

	switch (request->operation) {
	case UKE_MI_FC2_READ_METADATA:
		return qcom_battmgr_uke_mifc_read_metadata(battmgr, lease, &request->value);
	case UKE_MI_FC2_OBSERVE_PEER:
		return qcom_battmgr_uke_mifc_observe_peer(battmgr, lease, request);
	case UKE_MI_FC2_SEED:
	case UKE_MI_FC2_CHALLENGE:
		memcpy(payload.data, request->data, sizeof(payload.data));
		phase = request->operation == UKE_MI_FC2_SEED ?
			UKE_MIFC_WRITE_SEED : UKE_MIFC_WRITE_CHALLENGE;
		ret = qcom_battmgr_uke_mifc_exchange(battmgr, lease, phase, &payload, NULL);
		memzero_explicit(&payload, sizeof(payload));
		return ret;
	case UKE_MI_FC2_READ_PROOF:
		ret = qcom_battmgr_uke_mifc_exchange(battmgr, lease, UKE_MIFC_READ_REPLY,
						     NULL, &payload);
		if (!ret)
			memcpy(request->data, payload.data, sizeof(request->data));
		memzero_explicit(&payload, sizeof(payload));
		return ret;
	case UKE_MI_FC2_QUERY_VERSION:
		scalar = UKE_MIFC_QUERY_VERSION;
		break;
	case UKE_MI_FC2_QUERY_VOLTAGE:
		scalar = UKE_MIFC_QUERY_VOLTAGE;
		break;
	case UKE_MI_FC2_QUERY_TEMPERATURE:
		scalar = UKE_MIFC_QUERY_TEMPERATURE;
		break;
	case UKE_MI_FC2_REJECT:
		scalar = UKE_MIFC_REJECT_PEER;
		break;
	case UKE_MI_FC2_ACCEPT:
		scalar = UKE_MIFC_ACCEPT_PEER;
		break;
	case UKE_MI_FC2_STOP:
		scalar = UKE_MIFC_VERIFY_STOP;
		break;
	default:
		return -EINVAL;
	}
	return qcom_battmgr_uke_mifc_command(battmgr, lease, scalar);
}

static long qcom_battmgr_uke_mifc_broker_ioctl(struct file *file, unsigned int cmd,
					       unsigned long arg)
{
	struct qcom_battmgr_uke_mifc_broker *broker = file->private_data;
	void __user *user = (void __user *)arg;
	struct uke_mi_fc2_request request;
	int ret;

	if (cmd != UKE_MI_FC2_EXCHANGE)
		return -ENOTTY;
	if (!capable(CAP_SYS_ADMIN))
		return -EACCES;
	if (copy_from_user(&request, user, sizeof(request))) {
		ret = -EFAULT;
		goto clear;
	}

	scoped_guard(mutex, &broker->lock) {
		if (task_tgid(current) != broker->owner) {
			ret = -EACCES;
			goto clear;
		}
		if (!broker->battmgr) {
			ret = -ENODEV;
			goto clear;
		}
		if (!qcom_battmgr_uke_mifc_broker_request_valid(&request)) {
			ret = -EINVAL;
			goto clear;
		}

		ret = qcom_battmgr_uke_mifc_broker_exchange(broker, &request);
		if (!ret && (request.operation == UKE_MI_FC2_READ_METADATA ||
			     request.operation == UKE_MI_FC2_READ_PROOF ||
			     request.operation == UKE_MI_FC2_OBSERVE_PEER) &&
		    copy_to_user(user, &request, sizeof(request))) {
			qcom_battmgr_uke_mifc_close_writes(&broker->lease);
			ret = -EFAULT;
		}
	}
clear:
	memzero_explicit(&request, sizeof(request));
	return ret;
}

static const struct file_operations qcom_battmgr_uke_mifc_broker_fops = {
	.owner = THIS_MODULE,
	.open = qcom_battmgr_uke_mifc_broker_open,
	.release = qcom_battmgr_uke_mifc_broker_release,
	.unlocked_ioctl = qcom_battmgr_uke_mifc_broker_ioctl,
	.compat_ioctl = compat_ptr_ioctl,
};

static void qcom_battmgr_uke_mifc_broker_unregister(void *data)
{
	struct qcom_battmgr_uke_mifc_broker *broker = data;

	misc_deregister(&broker->misc);
	scoped_guard(mutex, &broker->lock) {
		broker->battmgr = NULL;
		memset(&broker->lease, 0, sizeof(broker->lease));
		put_device(broker->attempted_partner);
		broker->attempted_partner = NULL;
	}
	kref_put(&broker->ref, qcom_battmgr_uke_mifc_broker_free);
}

static int qcom_battmgr_uke_mifc_broker_register(struct qcom_battmgr *battmgr)
{
	struct qcom_battmgr_uke_mifc_broker *broker;
	int ret;

	broker = kzalloc_obj(*broker);
	if (!broker)
		return -ENOMEM;

	kref_init(&broker->ref);
	mutex_init(&broker->lock);
	broker->battmgr = battmgr;
	broker->misc.minor = MISC_DYNAMIC_MINOR;
	broker->misc.name = "uke-mi-fc2";
	broker->misc.fops = &qcom_battmgr_uke_mifc_broker_fops;
	broker->misc.parent = battmgr->dev;
	broker->misc.mode = 0600;
	ret = misc_register(&broker->misc);
	if (ret) {
		kref_put(&broker->ref, qcom_battmgr_uke_mifc_broker_free);
		return ret;
	}
	return devm_add_action_or_reset(battmgr->dev,
				       qcom_battmgr_uke_mifc_broker_unregister, broker);
}
#endif

static ssize_t uke_mifc_session_show(struct device *dev,
				     struct device_attribute *attr, char *buf)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	struct qcom_battmgr_uke_observation observation;
	u32 firmware, source, online, online_after;
	u32 real_type = 0, pdo2 = 0, pd_state = 0, uvdm_state = 0, svid = 0;
	u32 id = 0, verify_cache = 0, verified = 0;
	u64 instance, received;
	unsigned long flags;
	ssize_t ret;

	if (!capable(CAP_SYS_ADMIN))
		return -EACCES;

	mutex_lock(&battmgr->lock);
	observation = qcom_battmgr_uke_observation_begin(battmgr, UKE_OBSERVE_MIFC);

	ret = qcom_battmgr_uke_status_read(battmgr, &observation, BATTMGR_USB_PROPERTY_GET,
					   USB_ONLINE, &online);
	if (ret)
		goto out;
	if (online > 1) {
		ret = -ENODATA;
		goto out;
	}
	if (!online)
		goto finish;

	/* The stock authenticator's real_type is XM wire 8, not USB wire 11. */
	ret = qcom_battmgr_uke_status_read(battmgr, &observation, UKE_INPUT_SUSPEND_GET,
					   UKE_XM_REAL_TYPE, &real_type);
	if (ret)
		goto out;
	if (real_type < UKE_XM_REAL_TYPE_PD || real_type > UKE_XM_REAL_TYPE_PD_PPS)
		goto check_online;

	ret = qcom_battmgr_uke_status_read(battmgr, &observation, UKE_INPUT_SUSPEND_GET,
					   UKE_XM_PD_PDO2, &pdo2);
	if (ret)
		goto out;
	if (!pdo2)
		goto check_online;
	ret = qcom_battmgr_uke_status_read(battmgr, &observation, UKE_INPUT_SUSPEND_GET,
					   UKE_XM_PD_CURRENT_STATE, &pd_state);
	if (ret)
		goto out;
	if (pd_state != UKE_XM_PD_SINK_READY)
		goto check_online;

	ret = qcom_battmgr_uke_status_read(battmgr, &observation, UKE_INPUT_SUSPEND_GET,
					   UKE_XM_UVDM_STATE, &uvdm_state);
	if (ret)
		goto out;
	if (uvdm_state > UKE_XM_UVDM_CONNECT) {
		ret = -ENODATA;
		goto out;
	}
	if (!uvdm_state)
		goto check_online;

	ret = qcom_battmgr_uke_status_read(battmgr, &observation, UKE_INPUT_SUSPEND_GET,
					   UKE_XM_ADAPTER_SVID, &svid);
	if (ret)
		goto out;
	if (svid > U16_MAX) {
		ret = -ENODATA;
		goto out;
	}
	if (svid != UKE_XM_MIFC_SVID)
		goto check_online;

	ret = qcom_battmgr_uke_status_read(battmgr, &observation, UKE_INPUT_SUSPEND_GET,
					   UKE_XM_ADAPTER_ID, &id);
	if (ret)
		goto out;
	/* The fitted firmware exposes a shadow cache, separate from the
	 * active verification phase and peer state.
	 */
	ret = qcom_battmgr_uke_status_read(battmgr, &observation, UKE_INPUT_SUSPEND_GET,
					   UKE_XM_PD_VERIFY_PROCESS, &verify_cache);
	if (ret)
		goto out;
	ret = qcom_battmgr_uke_status_read(battmgr, &observation, UKE_INPUT_SUSPEND_GET,
					   UKE_XM_PD_VERIFIED, &verified);
	if (ret)
		goto out;
	if (verify_cache > 1 || verified > 1) {
		ret = -ENODATA;
		goto out;
	}

check_online:
	ret = qcom_battmgr_uke_status_read(battmgr, &observation, BATTMGR_USB_PROPERTY_GET,
					   USB_ONLINE, &online_after);
	if (ret)
		goto out;
	if (online_after != online) {
		ret = -EAGAIN;
		goto out;
	}
finish:
	spin_lock_irqsave(&tx->lock, flags);
	ret = qcom_battmgr_uke_observation_check(battmgr, &observation);
	instance = tx->instance_ns;
	firmware = tx->firmware_generation;
	source = tx->source_generation;
	received = tx->receipt_ns;
	spin_unlock_irqrestore(&tx->lock, flags);
	if (!ret)
		ret = sysfs_emit(buf,
				 "1 %llu %u %u %u %llu %u %u %u %u %u %u %u %u %u\n",
				 instance, observation.generation, firmware, source, received,
				 online, real_type, pdo2, pd_state, uvdm_state,
				 svid, id, verify_cache, verified);
out:
	mutex_unlock(&battmgr->lock);
	return ret;
}
static DEVICE_ATTR_ADMIN_RO(uke_mifc_session);

#define UKE_USB_TYPE_FLASH_HVDCP35	0x82
#define UKE_USB_TYPE_FLASH_CLASS_B	0x84
#define UKE_CONNECTOR_HOT_DECI_C		600

static int qcom_battmgr_uke_wired_recharge_sample(struct qcom_battmgr *battmgr,
						 const struct qcom_battmgr_uke_observation *obs,
						 u32 *source_eligible, u32 *charging)
{
	static const struct {
		u32 opcode, property, expected;
	} required[] = {
		{ BATTMGR_BAT_PROPERTY_GET, BATT_HEALTH, POWER_SUPPLY_HEALTH_GOOD },
		{ UKE_INPUT_SUSPEND_GET, UKE_XM_PACK_AUTHENTIC, 1 },
		{ UKE_INPUT_SUSPEND_GET, UKE_XM_BATTERY_ADAPTER_MATCH, 1 },
	};
	u32 value, type, status;
	int ret;

	*source_eligible = 0;
	*charging = 0;
	ret = qcom_battmgr_uke_status_read(battmgr, obs, BATTMGR_USB_PROPERTY_GET,
					   USB_ONLINE, &value);
	if (ret || !value)
		return ret;

	ret = qcom_battmgr_uke_status_read(battmgr, obs, BATTMGR_USB_PROPERTY_GET,
					   UKE_USB_REAL_TYPE, &type);
	if (ret)
		return ret;
	/* The fitted fast wired cases do not depend on the PD verification shadow. */
	if (type != UKE_USB_TYPE_FLASH_HVDCP35 && type != UKE_USB_TYPE_FLASH_CLASS_B)
		return 0;

	ret = qcom_battmgr_uke_status_read(battmgr, obs, BATTMGR_WLS_PROPERTY_GET,
					   WLS_ONLINE, &value);
	if (ret || value)
		return ret;
	ret = qcom_battmgr_uke_status_read(battmgr, obs, BATTMGR_BAT_PROPERTY_GET,
					   BATT_STATUS, &status);
	if (ret)
		return ret;
	if (status != POWER_SUPPLY_STATUS_CHARGING &&
	    status != POWER_SUPPLY_STATUS_NOT_CHARGING &&
	    status != POWER_SUPPLY_STATUS_FULL)
		return 0;

	for (unsigned int i = 0; i < ARRAY_SIZE(required); i++) {
		ret = qcom_battmgr_uke_status_read(battmgr, obs, required[i].opcode,
						   required[i].property, &value);
		if (ret || value != required[i].expected)
			return ret;
	}
	ret = qcom_battmgr_uke_status_read(battmgr, obs, UKE_INPUT_SUSPEND_GET,
					   UKE_XM_CONNECTOR_TEMP, &value);
	if (ret || value > UKE_CONNECTOR_HOT_DECI_C)
		return ret;

	ret = qcom_battmgr_uke_status_read(battmgr, obs, BATTMGR_USB_PROPERTY_GET,
					   UKE_USB_REAL_TYPE, &value);
	if (ret || value != type)
		return ret ?: -EAGAIN;
	ret = qcom_battmgr_uke_status_read(battmgr, obs, BATTMGR_USB_PROPERTY_GET,
					   USB_ONLINE, &value);
	if (ret || !value)
		return ret ?: -EAGAIN;
	*source_eligible = 1;
	*charging = status == POWER_SUPPLY_STATUS_CHARGING;
	return 0;
}

static ssize_t uke_wired_recharge_eligibility_show(struct device *dev,
						  struct device_attribute *attr, char *buf)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	struct qcom_battmgr_uke_observation obs;
	unsigned long flags;
	u32 source_eligible, charging;
	u64 received;
	ssize_t ret;

	if (!capable(CAP_SYS_ADMIN))
		return -EACCES;
	if (!mutex_trylock(&battmgr->lock))
		return -EBUSY;

	obs = qcom_battmgr_uke_observation_begin(battmgr, UKE_OBSERVE_WIRED_RECHARGE);
	ret = qcom_battmgr_uke_wired_recharge_sample(battmgr, &obs, &source_eligible,
						    &charging);
	if (!ret) {
		spin_lock_irqsave(&tx->lock, flags);
		ret = qcom_battmgr_uke_observation_check(battmgr, &obs);
		received = tx->receipt_ns;
		spin_unlock_irqrestore(&tx->lock, flags);
	}
	if (!ret)
		ret = sysfs_emit(buf, "1 %llu %u %u %u %llu %u %u\n",
				 obs.instance, obs.generation, obs.firmware, obs.source,
				 received, source_eligible, charging);
	mutex_unlock(&battmgr->lock);
	return ret;
}
static DEVICE_ATTR_ADMIN_RO(uke_wired_recharge_eligibility);

/* The vendor SOC setter leaves CV, charge current and port protection
 * under firmware control. This operation requires an already active cap.
 */
static int qcom_battmgr_uke_manual_pair(struct qcom_battmgr *battmgr, u32 start, u32 end)
{
	const unsigned int props[] = { BATT_PRESENT, BATT_HEALTH };
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	struct qcom_battmgr_uke_settings before, after;
	struct qcom_battmgr_uke_protection protection;
	struct qcom_battmgr_charge_ctrl_request limit = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.hdr.opcode = cpu_to_le32(BATTMGR_CHG_CTRL_LIMIT_EN),
		.enable = cpu_to_le32(1),
		.target_soc = cpu_to_le32(end),
		.delta_soc = cpu_to_le32(end - start),
	};
	u64 began = ktime_get_boottime_ns();
	unsigned long flags;
	unsigned int i;
	u32 value;
	int ret;

	lockdep_assert_held(&battmgr->lock);
	if (!IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_THRESHOLDS) ||
	    battmgr->variant != QCOM_BATTMGR_UKE)
		return -EOPNOTSUPP;
	if (qcom_battmgr_uke_settings_uncertain(battmgr))
		return -EUCLEAN;
	if (battmgr->protection.wet_latched || battmgr->protection.faults)
		return -EACCES;

	ret = qcom_battmgr_uke_settings_change_read(battmgr, &before);
	if (ret)
		return ret;
	if (!before.enabled)
		return -EOPNOTSUPP;

	for (i = 0; i < ARRAY_SIZE(props); i++) {
		ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET,
						   props[i], 0);
		if (ret)
			return ret;
	}
	if (!battmgr->info.present || battmgr->status.health != POWER_SUPPLY_HEALTH_GOOD)
		return -ERANGE;

	ret = qcom_battmgr_uke_protection_read(battmgr, &protection);
	if (ret)
		return ret;
	if (protection.moisture || battmgr->protection.wet_latched)
		return -EACCES;
	ret = qcom_battmgr_uke_oem_status_read(battmgr, UKE_INPUT_SUSPEND_GET,
					     UKE_XM_CC_SHORT_VBUS, &value);
	if (ret || value)
		return ret ? ret : -EACCES;
	ret = qcom_battmgr_uke_oem_status_read(battmgr, UKE_INPUT_SUSPEND_GET,
					     UKE_XM_PACK_AUTHENTIC, &value);
	if (ret || value != 1)
		return ret ? ret : -EACCES;

	/* A less restrictive SOC window needs a fresh, valid pack reading. */
	if (start > before.start || end > before.end) {
		ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET,
						  BATT_TEMP, 0);
		if (ret)
			return ret;
	}

	spin_lock_irqsave(&tx->lock, flags);
	if (!battmgr->service_up || tx->desynced || tx->suspended || tx->removing ||
	    before.instance != tx->instance_ns || before.generation != tx->generation ||
	    before.firmware != tx->firmware_generation || before.source != tx->source_generation ||
	    before.settings_generation != tx->settings_generation) {
		ret = -ESTALE;
	} else if (qcom_battmgr_uke_control_live(battmgr, false)) {
		ret = -EBUSY;
	} else {
		battmgr->manual_pair.began_ns = began;
		battmgr->manual_pair.generation = before.generation;
		battmgr->manual_pair.firmware = before.firmware;
		battmgr->manual_pair.source = before.source;
		battmgr->manual_pair.settings = before.settings_generation;
		battmgr->manual_pair.start = start;
		battmgr->manual_pair.end = end;
		battmgr->manual_pair.armed = true;
		WRITE_ONCE(battmgr->manual_pair.uncertain, true);
		ret = 0;
	}
	spin_unlock_irqrestore(&tx->lock, flags);
	if (ret)
		return ret;

	ret = qcom_battmgr_request(battmgr, &limit, sizeof(limit));
	spin_lock_irqsave(&tx->lock, flags);
	battmgr->manual_pair.armed = false;
	spin_unlock_irqrestore(&tx->lock, flags);
	if (ret)
		return ret;

	ret = qcom_battmgr_uke_settings_read(battmgr, &after, false);
	if (ret)
		return ret;
	if (!after.enabled || after.start != start || after.end != end ||
	    after.instance != before.instance || after.generation != before.generation ||
	    after.firmware != before.firmware || after.source != before.source)
		return -EREMOTEIO;

	WRITE_ONCE(battmgr->manual_pair.uncertain, false);
	return 0;
}

static ssize_t uke_charge_manual_pair_show(struct device *dev, struct device_attribute *attr,
					   char *buf)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);

	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	guard(mutex)(&battmgr->lock);
	return sysfs_emit(buf, "%d\n", IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_THRESHOLDS) &&
			  battmgr->variant == QCOM_BATTMGR_UKE &&
			  !qcom_battmgr_uke_settings_uncertain(battmgr));
}

static ssize_t uke_charge_manual_pair_store(struct device *dev, struct device_attribute *attr,
					    const char *buf, size_t count)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	char data[64], *word[2];
	u32 start, end;
	int ret;

	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	ret = qcom_battmgr_uke_control_words(buf, count, data, sizeof(data),
					     word, ARRAY_SIZE(word));
	if (ret || kstrtou32(word[0], 10, &start) || kstrtou32(word[1], 10, &end) ||
	    start < CHARGE_CTRL_START_THR_MIN || start > CHARGE_CTRL_START_THR_MAX ||
	    end < CHARGE_CTRL_END_THR_MIN || end > CHARGE_CTRL_END_THR_MAX || start >= end)
		return -EINVAL;

	mutex_lock(&battmgr->lock);
	ret = qcom_battmgr_uke_manual_pair(battmgr, start, end);
	mutex_unlock(&battmgr->lock);
	if (!ret)
		power_supply_changed(battmgr->bat_psy);
	return ret ? ret : count;
}
static DEVICE_ATTR_ADMIN_RW(uke_charge_manual_pair);

static int qcom_battmgr_uke_night_charging(struct qcom_battmgr *battmgr, bool enabled)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	struct qcom_battmgr_uke_settings before, after;
	struct qcom_battmgr_uke_protection protection;
	struct qcom_battmgr_property_request request = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.hdr.opcode = cpu_to_le32(UKE_INPUT_SUSPEND_SET),
		.property = cpu_to_le32(UKE_XM_NIGHT_CHARGING),
		.value = cpu_to_le32(enabled),
	};
	unsigned long flags;
	u64 began = ktime_get_boottime_ns();
	u32 reported;
	int ret;

	lockdep_assert_held(&battmgr->lock);
	if (battmgr->variant != QCOM_BATTMGR_UKE ||
	    !IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_OEM_STATUS))
		return -EOPNOTSUPP;
	if (qcom_battmgr_uke_settings_uncertain(battmgr))
		return -EUCLEAN;

	ret = qcom_battmgr_uke_settings_change_read(battmgr, &before);
	if (ret)
		return ret;
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET, BATT_PRESENT, 0);
	if (ret)
		return ret;
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET, BATT_HEALTH, 0);
	if (ret)
		return ret;
	if (!battmgr->info.present || battmgr->status.health != POWER_SUPPLY_HEALTH_GOOD)
		return -ERANGE;
	ret = qcom_battmgr_uke_protection_read(battmgr, &protection);
	if (ret || protection.moisture)
		return ret ? ret : -EACCES;
	ret = qcom_battmgr_uke_oem_status_read(battmgr, UKE_INPUT_SUSPEND_GET,
					     UKE_XM_CC_SHORT_VBUS, &reported);
	if (ret || reported)
		return ret ? ret : -EACCES;
	ret = qcom_battmgr_uke_oem_status_read(battmgr, UKE_INPUT_SUSPEND_GET,
					     UKE_XM_PACK_AUTHENTIC, &reported);
	if (ret || reported != 1)
		return ret ? ret : -EACCES;
	ret = qcom_battmgr_uke_oem_status_read(battmgr, UKE_INPUT_SUSPEND_GET,
					     UKE_XM_NIGHT_CHARGING, &reported);
	if (ret || reported > 1)
		return ret ? ret : -ENODATA;

	spin_lock_irqsave(&tx->lock, flags);
	battmgr->night_charging.before = before;
	battmgr->night_charging.began_ns = began;
	if (!qcom_battmgr_uke_night_context_valid(battmgr)) {
		spin_unlock_irqrestore(&tx->lock, flags);
		return -ESTALE;
	}
	if (reported == enabled) {
		spin_unlock_irqrestore(&tx->lock, flags);
		return 0;
	}
	battmgr->night_charging.enabled = enabled;
	battmgr->night_charging.armed = true;
	battmgr->night_charging.uncertain = true;
	spin_unlock_irqrestore(&tx->lock, flags);

	ret = qcom_battmgr_request(battmgr, &request, sizeof(request));
	spin_lock_irqsave(&tx->lock, flags);
	battmgr->night_charging.armed = false;
	spin_unlock_irqrestore(&tx->lock, flags);
	if (ret)
		return ret;

	ret = qcom_battmgr_uke_oem_status_read(battmgr, UKE_INPUT_SUSPEND_GET,
					     UKE_XM_NIGHT_CHARGING, &reported);
	if (ret || reported != enabled)
		return ret ? ret : -EREMOTEIO;
	ret = qcom_battmgr_uke_settings_read(battmgr, &after, false);
	if (ret)
		return ret;
	if (after.enabled != before.enabled || after.start != before.start ||
	    after.end != before.end ||
	    after.instance != before.instance || after.generation != before.generation ||
	    after.firmware != before.firmware || after.source != before.source)
		return -EREMOTEIO;

	battmgr->night_charging.uncertain = false;
	return 0;
}

static ssize_t uke_charge_night_mode_store(struct device *dev, struct device_attribute *attr,
					   const char *buf, size_t count)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	bool enabled;
	int ret;

	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	if (kstrtobool(buf, &enabled))
		return -EINVAL;

	mutex_lock(&battmgr->lock);
	ret = qcom_battmgr_uke_night_charging(battmgr, enabled);
	mutex_unlock(&battmgr->lock);
	if (!ret)
		power_supply_changed(battmgr->bat_psy);
	return ret ? ret : count;
}
static DEVICE_ATTR_WO(uke_charge_night_mode);

/* Bracket separate OEM reads without sending another GLINK request. */
static ssize_t uke_oem_sample_clock_show(struct device *dev,
					 struct device_attribute *attr, char *buf)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	u32 generation, firmware, source, settings;
	u64 instance, now;
	unsigned long flags;

	if (!capable(CAP_SYS_ADMIN))
		return -EACCES;
	if (battmgr->variant != QCOM_BATTMGR_UKE)
		return -EOPNOTSUPP;
	spin_lock_irqsave(&tx->lock, flags);
	if (!qcom_battmgr_uke_can_publish(battmgr, tx->generation) ||
	    tx->pending || tx->mifc_uncertain) {
		spin_unlock_irqrestore(&tx->lock, flags);
		return -EAGAIN;
	}
	instance = tx->instance_ns;
	generation = tx->generation;
	firmware = tx->firmware_generation;
	source = tx->source_generation;
	settings = tx->settings_generation;
	now = ktime_get_boottime_ns();
	spin_unlock_irqrestore(&tx->lock, flags);

	if (!instance || now < instance)
		return -EAGAIN;
	return sysfs_emit(buf, "1 %llu %u %u %u %u %llu\n", instance, generation,
			  firmware, source, settings, now);
}
static DEVICE_ATTR_ADMIN_RO(uke_oem_sample_clock);

static bool uke_gauge_value_valid(u32 property, u32 value)
{
	if (value == INT_MAX || value == (u32)INT_MIN)
		return false;

	switch (property) {
	case UKE_XM_FG1_VOL:
	case UKE_XM_FG2_VOL:
		/*
		 * Single mode returns zero. A failed read can yield exactly
		 * 3.7 V, indistinguishable from a real sample at that voltage.
		 */
		return value && value != 3700000 && value < U16_MAX * 1000U &&
		       !(value % 1000);
	case UKE_XM_FG1_FCC:
	case UKE_XM_FG2_FCC:
	case UKE_XM_FG1_VOL_MAX:
	case UKE_XM_MAX_LIFE_VOL:
		return (s32)value > 0;
	case UKE_XM_FG1_SOH:
	case UKE_XM_FG2_SOH:
		return value > 0 && value <= 100;
	case UKE_XM_FG1_RSOC:
	case UKE_XM_FG2_RSOC:
		return value <= 10000;
	case UKE_XM_AFP_TEMP:
	case UKE_XM_FG1_TSIM:
	case UKE_XM_FG1_TAMBIENT:
	case UKE_XM_FG1_AI:
	case UKE_XM_FG2_TEMP_MAX:
	case UKE_XM_AVERAGE_CURRENT:
	case UKE_XM_AVERAGE_TEMPERATURE:
	case UKE_XM_FG1_IBATT:
	case UKE_XM_FG2_IBATT:
	case UKE_XM_FG1_TEMP:
	case UKE_XM_FG2_TEMP:
	case UKE_XM_FG1_CURRENT_MAX:
	case UKE_XM_FG1_TEMP_MAX:
	case UKE_XM_MAX_LIFE_TEMP:
		return true;
	default:
		return (s32)value >= 0;
	}
}

/* A known XM map alone does not establish independent gauge selectors. */
static const struct uke_gauge_profile {
	const char *name;
	bool paired;
	u8 digest[32];
} uke_gauge_profiles[] = {
	{
		.name = "global-3.0.304.0",
		/* The fitted ADSP configuration uses the single gauge path. */
		.paired = false,
		.digest = {
			0xd8, 0xbf, 0x5e, 0x1f, 0x1c, 0x77, 0x95, 0xf7,
			0x66, 0xf2, 0x20, 0x46, 0xc2, 0xd7, 0x7f, 0x81,
			0xf3, 0x34, 0xd0, 0x03, 0x5a, 0x9a, 0x49, 0x4a,
			0xe9, 0xd9, 0xc2, 0x81, 0xbd, 0x2a, 0x6a, 0x59,
		},
	},
};

/* Optional provider. Do not load or start a remote processor for a read. */
static const struct uke_gauge_profile *uke_gauge_profile_get(u64 *boot)
{
	typeof(&qcom_uke_adsp_manifest) get;
	u8 digest[32];
	unsigned int i;

	*boot = 0;
	get = symbol_get(qcom_uke_adsp_manifest);
	if (!get)
		return NULL;
	*boot = get(digest);
	symbol_put(qcom_uke_adsp_manifest);
	if (!*boot)
		return NULL;
	for (i = 0; i < ARRAY_SIZE(uke_gauge_profiles); i++)
		if (!memcmp(digest, uke_gauge_profiles[i].digest, sizeof(digest)))
			return &uke_gauge_profiles[i];
	return NULL;
}

static bool uke_profile_supports(u64 *boot, bool paired)
{
	const struct uke_gauge_profile *profile = uke_gauge_profile_get(boot);

	return profile && (!paired || profile->paired);
}

static bool uke_pair_same_epoch(const struct uke_pair_log *log, u64 boot,
				const struct qcom_battmgr_uke_observation *obs)
{
	return log && log->count && log->boot == boot &&
	       log->epoch.instance == obs->instance &&
	       log->epoch.generation == obs->generation &&
	       log->epoch.firmware == obs->firmware &&
	       log->epoch.source == obs->source &&
	       log->epoch.settings == obs->settings;
}

/* Screening for a passive load step, never a calibrated impedance test. */
static s64 uke_step_uohm(const u32 *old, const u32 *v, unsigned int n)
{
	s32 i0 = old[PAIR_I + n], i1 = v[PAIR_I + n];
	s32 t = v[PAIR_T + n];
	s32 dv = (s32)old[PAIR_V + n] - (s32)v[PAIR_V + n];
	s32 di;

	if (i0 <= 0 || i1 <= 0 || i0 % 1000 || i1 % 1000 ||
	    t == 25 || t == 50 || old[PAIR_T + n] != v[PAIR_T + n] ||
	    old[PAIR_SOC + n] != v[PAIR_SOC + n])
		return -1;
	di = i1 - i0;
	/* Require opposite voltage/current movement beyond one raw count. */
	if (abs(di) < 2000 || abs(dv) < 2000 || (di < 0) != (dv < 0))
		return -1;
	return DIV_ROUND_CLOSEST_ULL((u64)abs(dv) * 1000000, abs(di));
}

static int uke_pair_record(struct uke_pair_log *log, u64 boot,
			   const struct qcom_battmgr_uke_observation *obs,
			   u64 start, u64 end, const u32 *v, char *buf, int len)
{
	struct uke_imbalance *entry;
	s64 step[2] = { -1, -1 };
	s32 loss[2] = {};
	u64 elapsed = 0;
	unsigned int n;

	if (!uke_pair_same_epoch(log, boot, obs)) {
		log->head = 0;
		log->count = 0;
		log->epoch = *obs;
		log->boot = boot;
	} else {
		u64 prev = log->entries[(log->head + UKE_HISTORY_SIZE - 1) %
					UKE_HISTORY_SIZE].end;

		if (start > prev && end > prev) {
			elapsed = end - prev;
			for (n = 0; n < 2; n++) {
				loss[n] = (s32)log->last[PAIR_RM + n] - (s32)v[PAIR_RM + n];
				if (elapsed <= NSEC_PER_SEC && end - start < start - prev &&
				    log->duration < start - prev)
					step[n] = uke_step_uohm(log->last, v, n);
			}
		}
	}

	memcpy(log->last, v, sizeof(log->last));
	log->duration = end - start;
	entry = &log->entries[log->head];
	*entry = (struct uke_imbalance) {
		.end = end,
		.uv = (s32)v[PAIR_V] - (s32)v[PAIR_V + 1],
		.temp = (s32)v[PAIR_T] - (s32)v[PAIR_T + 1],
		.rm = (s32)v[PAIR_RM] - (s32)v[PAIR_RM + 1],
		.fcc = (s32)v[PAIR_FCC] - (s32)v[PAIR_FCC + 1],
		.soc = (s32)v[PAIR_SOC] - (s32)v[PAIR_SOC + 1],
		.soh = (s32)v[PAIR_SOH] - (s32)v[PAIR_SOH + 1],
	};
	log->head = (log->head + 1) % UKE_HISTORY_SIZE;
	if (log->count < UKE_HISTORY_SIZE)
		log->count++;

	for (n = 0; n < 2; n++) {
		if (v[PAIR_T + n] == 25 || v[PAIR_T + n] == 50)
			entry->ambiguous |= BIT(n);
		if ((s32)v[PAIR_I + n] == -500000)
			entry->ambiguous |= BIT(2 + n);
	}

	return len + sysfs_emit_at(buf, len, " %d %d %d %d %d %d %llu %d %d %lld %lld %u\n",
				   entry->uv, entry->temp, entry->rm, entry->fcc,
				   entry->soc, entry->soh, elapsed, loss[0], loss[1],
				   step[0], step[1], entry->ambiguous);
}

/* Return complete, same-generation readings only. No refresh timer or SET. */
static ssize_t uke_snapshot_show(struct device *dev, char *buf,
				 enum qcom_battmgr_uke_observation_kind kind)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	struct qcom_battmgr_uke_observation obs;
	const u32 *fields;
	u32 values[UKE_SNAPSHOT_MAX];
	u32 missing = 0;
	u32 opcode = kind == UKE_OBSERVE_CAPACITY ? BATTMGR_BAT_PROPERTY_GET :
						     UKE_INPUT_SUSPEND_GET;
	u64 boot = 0, cookie;
	u64 started = 0, finished = 0;
	unsigned int i, count;
	unsigned long flags;
	int ret;

	if (!capable(CAP_SYS_ADMIN))
		return -EACCES;
	if (battmgr->variant != QCOM_BATTMGR_UKE || !uke_snapshot_enabled(kind))
		return -EOPNOTSUPP;
	count = uke_snapshots[kind].count;
	if (!mutex_trylock(&battmgr->lock))
		return -EBUSY;
	fields = uke_snapshots[kind].fields;
	obs = qcom_battmgr_uke_observation_begin(battmgr, kind);
	if ((uke_snapshots[kind].dual || uke_snapshots[kind].global) &&
	    !uke_profile_supports(&boot, uke_snapshots[kind].dual)) {
		ret = -EOPNOTSUPP;
		goto out;
	}
	if (kind == UKE_OBSERVE_PAIR && !battmgr->pair_log) {
		ret = -ENOMEM;
		goto out;
	}
	if (uke_snapshots[kind].gauge)
		started = ktime_get_boottime_ns();
	for (i = 0; i < count; i++) {
		if (fatal_signal_pending(current)) {
			ret = -EINTR;
			goto out;
		}
		ret = qcom_battmgr_uke_status_read(battmgr, &obs, opcode,
						   uke_snapshot_wire(kind, fields[i]), &values[i]);
		if (ret)
			goto out;
		if (boot && (!uke_profile_supports(&cookie, uke_snapshots[kind].dual) ||
			     boot != cookie)) {
			ret = -EAGAIN;
			goto out;
		}
		if (kind == UKE_OBSERVE_CAPACITY) {
			if (!values[i] || values[i] > INT_MAX) {
				ret = -ENODATA;
				goto out;
			}
		} else if (uke_snapshots[kind].gauge &&
			   !uke_gauge_value_valid(fields[i], values[i])) {
			/* Only a completed GET with an invalid value can be skipped. */
			if (kind == UKE_OBSERVE_FG_EXTREMA) {
				missing |= BIT(i);
				continue;
			}
			ret = -ENODATA;
			goto out;
		}
		if (kind == UKE_OBSERVE_PAIR && (i == PAIR_T || i == PAIR_T + 1) &&
		    ((s32)values[i] < S16_MIN || (s32)values[i] > S16_MAX)) {
			ret = -ENODATA;
			goto out;
		}
	}

	spin_lock_irqsave(&tx->lock, flags);
	ret = qcom_battmgr_uke_observation_check(battmgr, &obs);
	if (!ret && uke_snapshots[kind].gauge)
		finished = ktime_get_boottime_ns();
	spin_unlock_irqrestore(&tx->lock, flags);
	if (ret)
		goto out;

	if (kind == UKE_OBSERVE_CAPACITY) {
		ret = sysfs_emit(buf, "%llu\n",
				 DIV_ROUND_CLOSEST_ULL((u64)values[0] * 10000, values[1]));
		goto out;
	}
	if (uke_snapshots[kind].gauge) {
		ret = sysfs_emit(buf, "1 %llu %u %u %u %u %llu %llu",
				 obs.instance, obs.generation, obs.firmware, obs.source,
				 obs.settings, started, finished);
		for (i = 0; i < count; i++) {
			if (missing & BIT(i))
				ret += sysfs_emit_at(buf, ret, " na");
			else
				ret += sysfs_emit_at(buf, ret, " %d", (s32)values[i]);
		}
		if (kind == UKE_OBSERVE_PAIR) {
			ret = uke_pair_record(battmgr->pair_log, boot, &obs, started,
					      finished, values, buf, ret);
			goto out;
		}
		ret += sysfs_emit_at(buf, ret, "\n");
		goto out;
	}

	if (kind == UKE_OBSERVE_PUMPS)
		ret = sysfs_emit(buf, "1 %u %u %u %u %u %u %u %u %u %u\n",
				 obs.generation, obs.firmware, obs.source, obs.settings,
				 values[0], values[1], values[2], values[3], values[4], values[5]);
	else if (kind == UKE_OBSERVE_PEN_DOCK)
		/* Keep the original seven-field ABI, including raw sentinel values. */
		ret = sysfs_emit(buf, "1 %u %u %u %u %u %u\n",
				 obs.generation, obs.firmware, obs.source,
				 values[0], values[1], values[2]);
	else if (kind == UKE_OBSERVE_FG1)
		ret = sysfs_emit(buf, "1 %u %u %u %u %d %d %d %d\n",
				 obs.generation, obs.firmware, obs.source, obs.settings,
				 (s32)values[0], (s32)values[1], (s32)values[2], (s32)values[3]);
	else
		ret = sysfs_emit(buf, "1 %u %u %u %u %u\n", obs.generation, obs.firmware,
				 obs.source, obs.settings, values[0]);
out:
	mutex_unlock(&battmgr->lock);
	return ret;
}

static ssize_t uke_focus_pen_dock_raw_show(struct device *dev,
					   struct device_attribute *attr, char *buf)
{
	return uke_snapshot_show(dev, buf, UKE_OBSERVE_PEN_DOCK);
}
static DEVICE_ATTR_ADMIN_RO(uke_focus_pen_dock_raw);

static ssize_t uke_oem_charge_pump_snapshot_show(struct device *dev,
						 struct device_attribute *attr, char *buf)
{
	return uke_snapshot_show(dev, buf, UKE_OBSERVE_PUMPS);
}
static DEVICE_ATTR_ADMIN_RO(uke_oem_charge_pump_snapshot);

static ssize_t uke_oem_fg1_snapshot_show(struct device *dev,
					 struct device_attribute *attr, char *buf)
{
	return uke_snapshot_show(dev, buf, UKE_OBSERVE_FG1);
}
static DEVICE_ATTR_ADMIN_RO(uke_oem_fg1_snapshot);

#define UKE_GAUGE_SNAPSHOT(_name, _kind)					\
	static ssize_t _name##_show(struct device *dev,				\
				    struct device_attribute *attr, char *buf)	\
	{									\
		return uke_snapshot_show(dev, buf, _kind);			\
	}									\
	static DEVICE_ATTR_ADMIN_RO(_name)

UKE_GAUGE_SNAPSHOT(uke_oem_fg_aging, UKE_OBSERVE_FG_AGING);
UKE_GAUGE_SNAPSHOT(uke_oem_fg_stress, UKE_OBSERVE_FG_STRESS);
UKE_GAUGE_SNAPSHOT(uke_oem_fg_lifetime, UKE_OBSERVE_FG_LIFETIME);
UKE_GAUGE_SNAPSHOT(uke_oem_fg_extrema_raw, UKE_OBSERVE_FG_EXTREMA);
UKE_GAUGE_SNAPSHOT(uke_oem_fraction_raw, UKE_OBSERVE_XM_FRACTION);
UKE_GAUGE_SNAPSHOT(uke_oem_depth_raw, UKE_OBSERVE_XM_DEPTH);
UKE_GAUGE_SNAPSHOT(uke_oem_health_raw, UKE_OBSERVE_XM_HEALTH);
UKE_GAUGE_SNAPSHOT(uke_oem_thermal_time_raw, UKE_OBSERVE_XM_THERMAL_TIME);
UKE_GAUGE_SNAPSHOT(uke_oem_smart_policy_raw, UKE_OBSERVE_XM_SMART_POLICY);
UKE_GAUGE_SNAPSHOT(uke_oem_mean_raw, UKE_OBSERVE_XM_MEAN);
UKE_GAUGE_SNAPSHOT(uke_oem_remaining_raw, UKE_OBSERVE_XM_REMAINING);
UKE_GAUGE_SNAPSHOT(uke_oem_design_raw, UKE_OBSERVE_XM_DESIGN);
UKE_GAUGE_SNAPSHOT(uke_oem_charge_raw, UKE_OBSERVE_XM_CHARGE);
UKE_GAUGE_SNAPSHOT(uke_oem_pump_raw, UKE_OBSERVE_XM_PUMP);
UKE_GAUGE_SNAPSHOT(uke_oem_usb_lines_raw, UKE_OBSERVE_XM_USB_LINES);
UKE_GAUGE_SNAPSHOT(uke_oem_paired_design_raw, UKE_OBSERVE_XM_PAIRED_DESIGN);
UKE_GAUGE_SNAPSHOT(uke_oem_qbg_raw, UKE_OBSERVE_XM_QBG);
UKE_GAUGE_SNAPSHOT(uke_oem_charger_status_raw, UKE_OBSERVE_XM_CHARGER_STATUS);
UKE_GAUGE_SNAPSHOT(uke_oem_ntc_parameters_raw, UKE_OBSERVE_XM_NTC_PARAMETERS);
UKE_GAUGE_SNAPSHOT(uke_oem_connector_status_raw, UKE_OBSERVE_XM_CONNECTOR_STATUS);
UKE_GAUGE_SNAPSHOT(uke_oem_afp_temperature_raw, UKE_OBSERVE_XM_AFP_TEMPERATURE);
UKE_GAUGE_SNAPSHOT(uke_oem_gauge_model_raw, UKE_OBSERVE_XM_GAUGE_MODEL);
UKE_GAUGE_SNAPSHOT(uke_oem_second_peak_raw, UKE_OBSERVE_XM_SECOND_PEAK);
UKE_GAUGE_SNAPSHOT(uke_oem_port_policy_raw, UKE_OBSERVE_XM_PORT_POLICY);
UKE_GAUGE_SNAPSHOT(uke_oem_pen_hall_raw, UKE_OBSERVE_XM_PEN_HALL);
UKE_GAUGE_SNAPSHOT(uke_oem_pen_tx_raw, UKE_OBSERVE_XM_PEN_TX);
UKE_GAUGE_SNAPSHOT(uke_oem_dual_gauge_aging, UKE_OBSERVE_DUAL_AGING);
UKE_GAUGE_SNAPSHOT(uke_oem_dual_gauge_state, UKE_OBSERVE_DUAL_STATE);

static ssize_t uke_oem_shutdown_delay_snapshot_show(struct device *dev,
						    struct device_attribute *attr, char *buf)
{
	return uke_snapshot_show(dev, buf, UKE_OBSERVE_SHUTDOWN_DELAY);
}
static DEVICE_ATTR_ADMIN_RO(uke_oem_shutdown_delay_snapshot);

static ssize_t qcom_battmgr_uke_oem_status_show(struct device *dev,
					       struct device_attribute *attr, char *buf)
{
	const struct uke_oem_status_attribute *field =
		container_of(attr, struct uke_oem_status_attribute, attr);
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	u32 value;
	int ret;

	if (!capable(CAP_SYS_ADMIN))
		return -EACCES;

	mutex_lock(&battmgr->lock);
	ret = qcom_battmgr_uke_oem_status_read(battmgr, field->opcode, field->property, &value);
	mutex_unlock(&battmgr->lock);
	if (ret)
		return ret;
	if (field->signed_value)
		return sysfs_emit(buf, "%d\n", (s32)value);
	return sysfs_emit(buf, "%u\n", value);
}

#define UKE_OEM_STATUS_ATTR(_name, _opcode, _property, _signed)		 \
	static struct uke_oem_status_attribute dev_attr_##_name = {		 \
		.attr = __ATTR(_name, 0400, qcom_battmgr_uke_oem_status_show, NULL), \
		.opcode = _opcode,						 \
		.property = _property,						 \
		.signed_value = _signed,						 \
	}

UKE_OEM_STATUS_ATTR(uke_oem_connector_temp_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_CONNECTOR_TEMP, true);
UKE_OEM_STATUS_ATTR(uke_oem_connector_temp2_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_CONNECTOR_TEMP2, true);
UKE_OEM_STATUS_ATTR(uke_oem_pack_authentic, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_PACK_AUTHENTIC, false);
UKE_OEM_STATUS_ATTR(uke_oem_ntc_alarm, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_NTC_ALARM, false);
UKE_OEM_STATUS_ATTR(uke_oem_pd_verified, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_PD_VERIFIED, false);
UKE_OEM_STATUS_ATTR(uke_oem_pd_verify_process_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_PD_VERIFY_PROCESS, false);
UKE_OEM_STATUS_ATTR(uke_oem_pd_current_state_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_PD_CURRENT_STATE, false);
UKE_OEM_STATUS_ATTR(uke_oem_pd_pdo2_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_PD_PDO2, false);
UKE_OEM_STATUS_ATTR(uke_oem_uvdm_state_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_UVDM_STATE, false);
UKE_OEM_STATUS_ATTR(uke_oem_charge_pump_mode_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_CP_MODE, false);
UKE_OEM_STATUS_ATTR(uke_oem_charge_pump_primary_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_CP_PRIMARY, false);
UKE_OEM_STATUS_ATTR(uke_oem_charge_pump_secondary_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_CP_SECONDARY, false);
UKE_OEM_STATUS_ATTR(uke_oem_charge_pump_primary_ibus_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_CP_PRIMARY_IBUS, false);
UKE_OEM_STATUS_ATTR(uke_oem_charge_pump_secondary_ibus_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_CP_SECONDARY_IBUS, false);
UKE_OEM_STATUS_ATTR(uke_oem_charge_pump_vbus_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_CP_VBUS, false);
UKE_OEM_STATUS_ATTR(uke_oem_power_class_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_POWER_CLASS, false);
UKE_OEM_STATUS_ATTR(uke_oem_cc_short_vbus, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_CC_SHORT_VBUS, false);
UKE_OEM_STATUS_ATTR(uke_oem_adapter_id_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_ADAPTER_ID, false);
UKE_OEM_STATUS_ATTR(uke_oem_adapter_svid_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_ADAPTER_SVID, false);
UKE_OEM_STATUS_ATTR(uke_oem_fast_charge_mode_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_FAST_CHARGE_MODE, false);
UKE_OEM_STATUS_ATTR(uke_oem_apdo_max_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_APDO_MAX, false);
UKE_OEM_STATUS_ATTR(uke_oem_night_charging_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_NIGHT_CHARGING, false);
UKE_OEM_STATUS_ATTR(uke_oem_sport_mode_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_SPORT_MODE, false);
UKE_OEM_STATUS_ATTR(uke_oem_smart_chg_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_SMART_CHG, false);
UKE_OEM_STATUS_ATTR(uke_oem_smart_sic_mode_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_SMART_SIC_MODE, false);
UKE_OEM_STATUS_ATTR(uke_oem_fg1_qmax_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_FG1_QMAX, true);
UKE_OEM_STATUS_ATTR(uke_oem_fg1_rm_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_FG1_RM, true);
UKE_OEM_STATUS_ATTR(uke_oem_fg1_fcc_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_FG1_FCC, true);
UKE_OEM_STATUS_ATTR(uke_oem_fg1_rsoc_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_FG1_RSOC, true);
UKE_OEM_STATUS_ATTR(uke_oem_handle_state_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_HANDLE_STATE, true);
UKE_OEM_STATUS_ATTR(uke_oem_handle_stop_charging_raw, UKE_INPUT_SUSPEND_GET,
		    UKE_XM_HANDLE_STOP_CHARGING, true);
UKE_OEM_STATUS_ATTR(uke_oem_batt_capacity_raw, BATTMGR_BAT_PROPERTY_GET,
		    BATT_CAPACITY, false);
UKE_OEM_STATUS_ATTR(uke_oem_batt_power_now_raw, BATTMGR_BAT_PROPERTY_GET,
		    UKE_BATT_POWER_NOW_WIRE, true);
UKE_OEM_STATUS_ATTR(uke_oem_batt_fcc_raw, BATTMGR_BAT_PROPERTY_GET,
		    UKE_BATT_FCC_WIRE, false);
UKE_OEM_STATUS_ATTR(uke_oem_batt_limit_raw, BATTMGR_BAT_PROPERTY_GET,
		    BATT_CHG_CTRL_LIM, false);
UKE_OEM_STATUS_ATTR(uke_oem_batt_limit_max_raw, BATTMGR_BAT_PROPERTY_GET,
		    BATT_CHG_CTRL_LIM_MAX, false);
UKE_OEM_STATUS_ATTR(uke_oem_usb_adapter_type_raw, BATTMGR_USB_PROPERTY_GET,
		    USB_ADAP_TYPE, false);
UKE_OEM_STATUS_ATTR(uke_oem_usb_real_type_raw, BATTMGR_USB_PROPERTY_GET,
		    UKE_USB_REAL_TYPE, false);
UKE_OEM_STATUS_ATTR(uke_oem_usb_typec_compliant_raw, BATTMGR_USB_PROPERTY_GET,
		    UKE_USB_TYPEC_COMPLIANT, false);
#endif

#if IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_OEM_STATUS)
static struct qcom_battmgr *uke_battery_manager(struct device *dev)
{
	return power_supply_get_drvdata(dev_get_drvdata(dev));
}

static ssize_t uke_capacity_soh_bp_show(struct device *dev, struct device_attribute *attr,
					char *buf)
{
	return uke_snapshot_show(uke_battery_manager(dev)->dev, buf, UKE_OBSERVE_CAPACITY);
}
static DEVICE_ATTR_ADMIN_RO(uke_capacity_soh_bp);

static ssize_t uke_dual_snapshot_show(struct device *dev, struct device_attribute *attr,
				       char *buf)
{
	return uke_snapshot_show(uke_battery_manager(dev)->dev, buf, UKE_OBSERVE_PAIR);
}
static DEVICE_ATTR_ADMIN_RO(uke_dual_snapshot);

static ssize_t uke_gauge_features_show(struct device *dev, struct device_attribute *attr,
					char *buf)
{
	const struct uke_gauge_profile *profile;
	u64 boot;

	if (!capable(CAP_SYS_ADMIN))
		return -EACCES;
	profile = uke_gauge_profile_get(&boot);
	return sysfs_emit(buf, "1 %s %u %u\n",
			  profile ? profile->name : (boot ? "unknown" : "unavailable"),
			  profile && profile->paired,
			  (unsigned int)READ_ONCE(uke_dual_gauge_304_observe));
}
static DEVICE_ATTR_ADMIN_RO(uke_gauge_features);

static ssize_t uke_imbalance_history_show(struct device *dev, struct device_attribute *attr,
					  char *buf)
{
	struct qcom_battmgr *battmgr = uke_battery_manager(dev);
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	struct qcom_battmgr_uke_observation obs;
	const struct uke_pair_log *log = battmgr->pair_log;
	unsigned long flags;
	unsigned int i, idx;
	u64 boot;
	int ret;

	if (!capable(CAP_SYS_ADMIN))
		return -EACCES;
	if (!uke_snapshot_enabled(UKE_OBSERVE_PAIR) || !uke_profile_supports(&boot, true))
		return -EOPNOTSUPP;
	if (!mutex_trylock(&battmgr->lock))
		return -EBUSY;
	obs = qcom_battmgr_uke_observation_begin(battmgr, UKE_OBSERVE_PAIR);
	spin_lock_irqsave(&tx->lock, flags);
	ret = qcom_battmgr_uke_observation_check(battmgr, &obs);
	spin_unlock_irqrestore(&tx->lock, flags);
	if (ret)
		goto out;
	if (!uke_pair_same_epoch(log, boot, &obs)) {
		ret = -ENODATA;
		goto out;
	}

	ret = sysfs_emit(buf, "1 %llu %u %u %u %u %u\n", obs.instance, obs.generation,
			 obs.firmware, obs.source, obs.settings, log->count);
	idx = (log->head + UKE_HISTORY_SIZE - log->count) % UKE_HISTORY_SIZE;
	for (i = 0; i < log->count; i++) {
		const struct uke_imbalance *e = &log->entries[idx];

		ret += sysfs_emit_at(buf, ret, "%llu %d %d %d %d %d %d %u\n", e->end,
				     e->uv, e->temp, e->rm, e->fcc, e->soc, e->soh,
				     e->ambiguous);
		idx = (idx + 1) % UKE_HISTORY_SIZE;
	}
out:
	mutex_unlock(&battmgr->lock);
	return ret;
}
static DEVICE_ATTR_ADMIN_RO(uke_imbalance_history);

static struct attribute *uke_battery_diagnostics[] = {
	&dev_attr_uke_gauge_features.attr,
	&dev_attr_uke_capacity_soh_bp.attr,
	&dev_attr_uke_dual_snapshot.attr,
	&dev_attr_uke_imbalance_history.attr,
	NULL,
};

static const struct attribute_group uke_battery_diagnostics_group = {
	.attrs = uke_battery_diagnostics,
};
#endif

static const struct attribute_group *uke_battery_groups[] = {
#if IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_OEM_STATUS)
	&uke_battery_diagnostics_group,
#endif
	NULL,
};

static struct attribute *qcom_battmgr_uke_attrs[] = {
#if IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_OEM_STATUS)
	&dev_attr_uke_oem_sample_clock.attr,
	&dev_attr_uke_oem_charge_pump_snapshot.attr,
	&dev_attr_uke_oem_fg1_snapshot.attr,
	&dev_attr_uke_oem_fg_aging.attr,
	&dev_attr_uke_oem_fg_stress.attr,
	&dev_attr_uke_oem_fg_lifetime.attr,
	&dev_attr_uke_oem_fg_extrema_raw.attr,
	&dev_attr_uke_oem_fraction_raw.attr,
	&dev_attr_uke_oem_depth_raw.attr,
	&dev_attr_uke_oem_health_raw.attr,
	&dev_attr_uke_oem_thermal_time_raw.attr,
	&dev_attr_uke_oem_smart_policy_raw.attr,
	&dev_attr_uke_oem_mean_raw.attr,
	&dev_attr_uke_oem_remaining_raw.attr,
	&dev_attr_uke_oem_design_raw.attr,
	&dev_attr_uke_oem_charge_raw.attr,
	&dev_attr_uke_oem_pump_raw.attr,
	&dev_attr_uke_oem_usb_lines_raw.attr,
	&dev_attr_uke_oem_paired_design_raw.attr,
	&dev_attr_uke_oem_qbg_raw.attr,
	&dev_attr_uke_oem_charger_status_raw.attr,
	&dev_attr_uke_oem_ntc_parameters_raw.attr,
	&dev_attr_uke_oem_connector_status_raw.attr,
	&dev_attr_uke_oem_afp_temperature_raw.attr,
	&dev_attr_uke_oem_gauge_model_raw.attr,
	&dev_attr_uke_oem_second_peak_raw.attr,
	&dev_attr_uke_oem_port_policy_raw.attr,
	&dev_attr_uke_oem_pen_hall_raw.attr,
	&dev_attr_uke_oem_pen_tx_raw.attr,
	&dev_attr_uke_oem_dual_gauge_aging.attr,
	&dev_attr_uke_oem_dual_gauge_state.attr,
	&dev_attr_uke_oem_shutdown_delay_snapshot.attr,
	&dev_attr_uke_focus_pen_dock_raw.attr,
	&dev_attr_uke_charge_manual_pair.attr,
	&dev_attr_uke_charge_night_mode.attr,
	&dev_attr_uke_oem_connector_temp_raw.attr.attr,
	&dev_attr_uke_oem_connector_temp2_raw.attr.attr,
	&dev_attr_uke_oem_pack_authentic.attr.attr,
	&dev_attr_uke_oem_ntc_alarm.attr.attr,
	&dev_attr_uke_oem_pd_verified.attr.attr,
	&dev_attr_uke_oem_pd_verify_process_raw.attr.attr,
	&dev_attr_uke_oem_pd_current_state_raw.attr.attr,
	&dev_attr_uke_oem_pd_pdo2_raw.attr.attr,
	&dev_attr_uke_oem_uvdm_state_raw.attr.attr,
	&dev_attr_uke_oem_charge_pump_mode_raw.attr.attr,
	&dev_attr_uke_oem_charge_pump_primary_raw.attr.attr,
	&dev_attr_uke_oem_charge_pump_secondary_raw.attr.attr,
	&dev_attr_uke_oem_charge_pump_primary_ibus_raw.attr.attr,
	&dev_attr_uke_oem_charge_pump_secondary_ibus_raw.attr.attr,
	&dev_attr_uke_oem_charge_pump_vbus_raw.attr.attr,
	&dev_attr_uke_oem_power_class_raw.attr.attr,
	&dev_attr_uke_oem_cc_short_vbus.attr.attr,
	&dev_attr_uke_oem_adapter_id_raw.attr.attr,
	&dev_attr_uke_oem_adapter_svid_raw.attr.attr,
	&dev_attr_uke_oem_fast_charge_mode_raw.attr.attr,
	&dev_attr_uke_oem_apdo_max_raw.attr.attr,
	&dev_attr_uke_oem_night_charging_raw.attr.attr,
	&dev_attr_uke_oem_sport_mode_raw.attr.attr,
	&dev_attr_uke_oem_smart_chg_raw.attr.attr,
	&dev_attr_uke_oem_smart_sic_mode_raw.attr.attr,
	&dev_attr_uke_oem_fg1_qmax_raw.attr.attr,
	&dev_attr_uke_oem_fg1_rm_raw.attr.attr,
	&dev_attr_uke_oem_fg1_fcc_raw.attr.attr,
	&dev_attr_uke_oem_fg1_rsoc_raw.attr.attr,
	&dev_attr_uke_oem_handle_state_raw.attr.attr,
	&dev_attr_uke_oem_handle_stop_charging_raw.attr.attr,
	&dev_attr_uke_oem_batt_capacity_raw.attr.attr,
	&dev_attr_uke_oem_batt_power_now_raw.attr.attr,
	&dev_attr_uke_oem_batt_fcc_raw.attr.attr,
	&dev_attr_uke_oem_batt_limit_raw.attr.attr,
	&dev_attr_uke_oem_batt_limit_max_raw.attr.attr,
	&dev_attr_uke_oem_usb_adapter_type_raw.attr.attr,
	&dev_attr_uke_oem_usb_real_type_raw.attr.attr,
	&dev_attr_uke_oem_usb_typec_compliant_raw.attr.attr,
#endif
	&dev_attr_uke_charge_protection_state.attr,
	&dev_attr_uke_charge_protection_observe_v2.attr,
	&dev_attr_uke_charge_wet_guard.attr,
	&dev_attr_uke_charge_protection.attr,
	&dev_attr_uke_charge_moisture_enable.attr,
	&dev_attr_uke_charge_screen.attr,
	&dev_attr_uke_battmgr_state.attr,
	&dev_attr_uke_mifc_session.attr,
	&dev_attr_uke_wired_recharge_eligibility.attr,
	&dev_attr_uke_usb_source_state.attr,
	&dev_attr_uke_charge_state.attr,
	&dev_attr_uke_charge_settings.attr,
	&dev_attr_uke_charge_enable_existing_cap.attr,
	&dev_attr_uke_charge_apply_existing_cap.attr,
	&dev_attr_uke_charge_apply_existing_cap_online.attr,
	&dev_attr_uke_charge_lease.attr,
	&dev_attr_uke_charge_thresholds.attr,
	&dev_attr_uke_charge_refresh.attr,
	&dev_attr_uke_charge_current_profile.attr,
	&dev_attr_uke_charge_current_ua.attr,
	NULL,
};
static const struct attribute_group qcom_battmgr_uke_group = {
	.attrs = qcom_battmgr_uke_attrs,
};

static void qcom_battmgr_uke_stop(void *data)
{
	struct qcom_battmgr *battmgr = data;
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	unsigned long flags;

	spin_lock_irqsave(&tx->lock, flags);
	tx->removing = true;
	smp_store_release(&battmgr->initial_service_done, true);
	tx->generation++;
	WRITE_ONCE(battmgr->service_up, false);
	if (tx->pending) {
		battmgr->error = -ENODEV;
		tx->desynced = true;
		complete(&battmgr->ack);
	}
	spin_unlock_irqrestore(&tx->lock, flags);
	if (IS_BUILTIN(CONFIG_DRM) && IS_ENABLED(CONFIG_DRM_PANEL_XIAOMI_O82) &&
	    battmgr->charge_screen_registered)
		uke_o82_charge_screen_unregister(&battmgr->charge_screen_nb);
	wake_up_all(&battmgr->initial_service_wait);
	cancel_delayed_work_sync(&battmgr->battery_status_work);
	cancel_work_sync(&battmgr->enable_work);
	cancel_work_sync(&battmgr->protection_event_work);
	if (qcom_battmgr_uke_publish_late(battmgr))
		cancel_work_sync(&battmgr->publish_battery_work);
	mutex_lock(&battmgr->lock);
	put_pid(battmgr->control.owner);
	battmgr->control.owner = NULL;
	mutex_unlock(&battmgr->lock);
}

static int qcom_battmgr_suspend(struct device *dev)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	unsigned long flags;

	if (battmgr->variant != QCOM_BATTMGR_UKE)
		return 0;
	/* Drain the current RPC while GLINK is awake, before blocking new requests. */
	cancel_work_sync(&battmgr->enable_work);
	if (qcom_battmgr_uke_publish_late(battmgr))
		cancel_work_sync(&battmgr->publish_battery_work);
	mutex_lock(&battmgr->lock);
	spin_lock_irqsave(&tx->lock, flags);
	if (tx->pending) {
		spin_unlock_irqrestore(&tx->lock, flags);
		mutex_unlock(&battmgr->lock);
		return -EBUSY;
	}
	tx->suspended = true;
	battmgr->control.invalidation_ns = ktime_get_boottime_ns();
	tx->generation++;
	spin_unlock_irqrestore(&tx->lock, flags);
	mutex_unlock(&battmgr->lock);
	cancel_delayed_work_sync(&battmgr->battery_status_work);
	cancel_work_sync(&battmgr->protection_event_work);
	return 0;
}

static int qcom_battmgr_resume(struct device *dev)
{
	struct qcom_battmgr *battmgr = dev_get_drvdata(dev);
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	unsigned long flags;

	if (battmgr->variant != QCOM_BATTMGR_UKE)
		return 0;
	spin_lock_irqsave(&tx->lock, flags);
	tx->suspended = false;
	tx->generation++;
	battmgr->battery_status_deadline = 0;
	if (battmgr->service_up && !tx->removing &&
	    (!tx->desynced || qcom_battmgr_uke_replacement_session(battmgr))) {
		schedule_work(&battmgr->enable_work);
		if (battmgr->battery_status_pending)
			mod_delayed_work(system_wq, &battmgr->battery_status_work, 0);
	}
	spin_unlock_irqrestore(&tx->lock, flags);
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(qcom_battmgr_pm_ops, qcom_battmgr_suspend,
			       qcom_battmgr_resume);

static const struct of_device_id qcom_battmgr_of_variants[] = {
	{ .compatible = "qcom,glymur-pmic-glink", .data = (void *)QCOM_BATTMGR_X1E80100 },
	{ .compatible = "qcom,kaanapali-pmic-glink", .data = (void *)QCOM_BATTMGR_SM8550 },
	{ .compatible = "qcom,sc8180x-pmic-glink", .data = (void *)QCOM_BATTMGR_SC8280XP },
	{ .compatible = "qcom,sc8280xp-pmic-glink", .data = (void *)QCOM_BATTMGR_SC8280XP },
	{ .compatible = "qcom,sm8550-pmic-glink", .data = (void *)QCOM_BATTMGR_SM8550 },
	{ .compatible = "qcom,x1e80100-pmic-glink", .data = (void *)QCOM_BATTMGR_X1E80100 },
	/* Unmatched devices falls back to QCOM_BATTMGR_SM8350 */
	{}
};

static char *qcom_battmgr_battery[] = { "battery" };

static void qcom_battmgr_uke_unpublish_battery(void *data)
{
	struct qcom_battmgr *battmgr = data;

	/* The PMIC client is already unregistered and its callbacks have drained. */
	if (battmgr->bat_psy) {
		power_supply_unregister(battmgr->bat_psy);
		battmgr->bat_psy = NULL;
	}
}

static int qcom_battmgr_probe(struct auxiliary_device *adev,
			      const struct auxiliary_device_id *id)
{
	const struct power_supply_desc *psy_desc;
	struct power_supply_config psy_cfg_supply = {};
	struct power_supply_config psy_cfg = {};
	const struct of_device_id *match;
	struct qcom_battmgr *battmgr;
	struct device *dev = &adev->dev;
	int ret;

	battmgr = devm_kzalloc_obj(dev, *battmgr);
	if (!battmgr)
		return -ENOMEM;

	battmgr->dev = dev;
	dev_set_drvdata(dev, battmgr);
	spin_lock_init(&battmgr->transaction.lock);
	battmgr->transaction.instance_ns = ktime_get_boottime_ns();

	psy_cfg.drv_data = battmgr;
	psy_cfg.fwnode = dev_fwnode(&adev->dev);

	psy_cfg_supply.drv_data = battmgr;
	psy_cfg_supply.fwnode = dev_fwnode(&adev->dev);
	psy_cfg_supply.supplied_to = qcom_battmgr_battery;
	psy_cfg_supply.num_supplicants = 1;

	mutex_init(&battmgr->lock);
	init_completion(&battmgr->ack);

	match = of_match_device(qcom_battmgr_of_variants, dev->parent);
	if (of_machine_is_compatible("xiaomi,uke")) {
		battmgr->variant = QCOM_BATTMGR_UKE;
		psy_cfg.attr_grp = uke_battery_groups;
		if (IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_OEM_STATUS) &&
		    READ_ONCE(uke_dual_gauge_304_observe))
			battmgr->pair_log = devm_kzalloc(dev, sizeof(*battmgr->pair_log),
							GFP_KERNEL);
		battmgr->unit = QCOM_BATTMGR_UNIT_mAh;
		INIT_DELAYED_WORK(&battmgr->battery_status_work, qcom_battmgr_uke_battery_status_worker);
		INIT_WORK(&battmgr->protection_event_work,
			  qcom_battmgr_uke_protection_event_worker);
		init_waitqueue_head(&battmgr->initial_service_wait);
		battmgr->initial_service_deadline = jiffies +
			msecs_to_jiffies(BATTMGR_UKE_INITIAL_SERVICE_MS);
	} else if (match)
		battmgr->variant = (unsigned long)match->data;
	else
		battmgr->variant = QCOM_BATTMGR_SM8350;

	ret = qcom_battmgr_charge_control_thresholds_init(battmgr);
	if (ret < 0)
		return dev_err_probe(dev, ret,
				     "failed to init battery charge control thresholds\n");

	if (qcom_battmgr_uke_publish_late(battmgr)) {
		INIT_WORK(&battmgr->publish_battery_work, qcom_battmgr_uke_publish_battery);
		/* This devres entry must outlive the PMIC client registration. */
		ret = devm_add_action_or_reset(dev, qcom_battmgr_uke_unpublish_battery, battmgr);
		if (ret)
			return ret;
	}

	if (battmgr->variant == QCOM_BATTMGR_SC8280XP ||
	    battmgr->variant == QCOM_BATTMGR_X1E80100) {
		if (battmgr->variant == QCOM_BATTMGR_X1E80100)
			psy_desc = &x1e80100_bat_psy_desc;
		else
			psy_desc = &sc8280xp_bat_psy_desc;

		battmgr->bat_psy = devm_power_supply_register(dev, psy_desc, &psy_cfg);
		if (IS_ERR(battmgr->bat_psy))
			return dev_err_probe(dev, PTR_ERR(battmgr->bat_psy),
					     "failed to register battery power supply\n");

		battmgr->ac_psy = devm_power_supply_register(dev, &sc8280xp_ac_psy_desc, &psy_cfg_supply);
		if (IS_ERR(battmgr->ac_psy))
			return dev_err_probe(dev, PTR_ERR(battmgr->ac_psy),
					     "failed to register AC power supply\n");

		battmgr->usb_psy = devm_power_supply_register(dev, &sc8280xp_usb_psy_desc, &psy_cfg_supply);
		if (IS_ERR(battmgr->usb_psy))
			return dev_err_probe(dev, PTR_ERR(battmgr->usb_psy),
					     "failed to register USB power supply\n");

		battmgr->wls_psy = devm_power_supply_register(dev, &sc8280xp_wls_psy_desc, &psy_cfg_supply);
		if (IS_ERR(battmgr->wls_psy))
			return dev_err_probe(dev, PTR_ERR(battmgr->wls_psy),
					     "failed to register wireless charing power supply\n");
	} else {
		if (battmgr->variant == QCOM_BATTMGR_UKE &&
		    IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_THRESHOLDS))
			psy_desc = &uke_control_bat_psy_desc;
		else if (battmgr->variant == QCOM_BATTMGR_SM8550)
			psy_desc = &sm8550_bat_psy_desc;
		else
			psy_desc = &sm8350_bat_psy_desc;

		if (!qcom_battmgr_uke_publish_late(battmgr)) {
			battmgr->bat_psy = devm_power_supply_register(dev, psy_desc, &psy_cfg);
			if (IS_ERR(battmgr->bat_psy))
				return dev_err_probe(dev, PTR_ERR(battmgr->bat_psy),
						     "failed to register battery power supply\n");
		}
		battmgr->usb_psy = devm_power_supply_register(dev, &sm8350_usb_psy_desc, &psy_cfg_supply);
		if (IS_ERR(battmgr->usb_psy))
			return dev_err_probe(dev, PTR_ERR(battmgr->usb_psy),
					     "failed to register USB power supply\n");

		battmgr->wls_psy = devm_power_supply_register(dev, &sm8350_wls_psy_desc, &psy_cfg_supply);
		if (IS_ERR(battmgr->wls_psy))
			return dev_err_probe(dev, PTR_ERR(battmgr->wls_psy),
					     "failed to register wireless charing power supply\n");
	}

	ret = devm_work_autocancel(dev, &battmgr->enable_work,
				   qcom_battmgr_enable_worker);
	if (ret)
		return ret;

	battmgr->client = devm_pmic_glink_client_alloc(dev, PMIC_GLINK_OWNER_BATTMGR,
						       qcom_battmgr_callback,
						       qcom_battmgr_pdr_notify,
						       battmgr);
	if (IS_ERR(battmgr->client))
		return PTR_ERR(battmgr->client);

	if (battmgr->variant == QCOM_BATTMGR_UKE) {
		ret = devm_device_add_group(dev, &qcom_battmgr_uke_group);
		if (ret)
			return ret;
		/* Drain request/worker users before devres unregisters the client. */
		ret = devm_add_action_or_reset(dev, qcom_battmgr_uke_stop, battmgr);
		if (ret)
			return ret;
		if (IS_BUILTIN(CONFIG_DRM) && IS_ENABLED(CONFIG_DRM_PANEL_XIAOMI_O82)) {
			battmgr->charge_screen_nb.notifier_call =
				qcom_battmgr_uke_charge_screen_changed;
			ret = uke_o82_charge_screen_register(&battmgr->charge_screen_nb);
			if (ret)
				dev_warn(dev, "could not observe O82 charge screen: %d\n", ret);
			else
				battmgr->charge_screen_registered = true;
		}
	}

	pmic_glink_client_register(battmgr->client);

#if IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_OEM_STATUS) && \
	IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_MIFC_BROKER)
	if (battmgr->variant == QCOM_BATTMGR_UKE) {
		ret = qcom_battmgr_uke_mifc_broker_register(battmgr);
		if (ret)
			dev_warn(dev, "could not register MI FC2 broker: %d\n", ret);
	}
#endif

	if (battmgr->variant == QCOM_BATTMGR_UKE && uke_shutdown_notify) {
		battmgr->shutdown_nb.notifier_call = qcom_battmgr_uke_shutdown_notify;
		battmgr->shutdown_nb.priority = 255;
		ret = devm_register_reboot_notifier(dev, &battmgr->shutdown_nb);
		if (ret)
			dev_warn(dev, "could not register PMIC shutdown notification: %d\n", ret);
	}

	return 0;
}

static const struct auxiliary_device_id qcom_battmgr_id_table[] = {
	{ .name = "pmic_glink.power-supply", },
	{},
};
MODULE_DEVICE_TABLE(auxiliary, qcom_battmgr_id_table);

static struct auxiliary_driver qcom_battmgr_driver = {
	.name = "pmic_glink_power_supply",
	.probe = qcom_battmgr_probe,
	.driver.pm = pm_sleep_ptr(&qcom_battmgr_pm_ops),
	.id_table = qcom_battmgr_id_table,
};

static int qcom_battmgr_uke_match_supplier(struct device *dev, const void *data)
{
	return READ_ONCE(dev->driver) == data;
}

#if IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_MIFC_BROKER)
/*
 * A charger may not expose its Xiaomi SVID until we are the data host.
 * PDO2 only admits discovery. The verifier still needs a fresh Xiaomi
 * identity, UVDM connect state and a genuine response on this attachment.
 */
static int qcom_battmgr_uke_mifc_preflight(struct qcom_battmgr *battmgr,
					   struct uke_mifc_attachment *attachment)
{
	struct qcom_battmgr_uke_transaction *tx = &battmgr->transaction;
	struct qcom_battmgr_uke_observation obs;
	struct qcom_battmgr_uke_protection protection;
	unsigned long flags;
	u32 online, type, state, pdo2, fault, phase, svid, id;
	int ret;

	lockdep_assert_held(&battmgr->lock);
	obs = qcom_battmgr_uke_observation_begin(battmgr, UKE_OBSERVE_MIFC);
	ret = qcom_battmgr_uke_status_read(battmgr, &obs, BATTMGR_USB_PROPERTY_GET,
					   USB_ONLINE, &online);
	if (ret || online != 1)
		return ret ?: -EAGAIN;
	ret = qcom_battmgr_uke_status_read(battmgr, &obs, UKE_INPUT_SUSPEND_GET,
					   UKE_XM_REAL_TYPE, &type);
	if (ret || type < UKE_XM_REAL_TYPE_PD || type > UKE_XM_REAL_TYPE_PD_PPS)
		return ret ?: -EAGAIN;
	ret = qcom_battmgr_uke_status_read(battmgr, &obs, UKE_INPUT_SUSPEND_GET,
					   UKE_XM_PD_PDO2, &pdo2);
	if (ret || !pdo2)
		return ret ?: -EAGAIN;
	ret = qcom_battmgr_uke_status_read(battmgr, &obs, UKE_INPUT_SUSPEND_GET,
					   UKE_XM_PD_CURRENT_STATE, &state);
	if (ret || state != UKE_XM_PD_SINK_READY)
		return ret ?: -EAGAIN;
	ret = qcom_battmgr_uke_mifc_initial_status(battmgr, &obs);
	if (ret)
		return ret;

	if (attachment) {
		ret = qcom_battmgr_uke_status_read(battmgr, &obs, UKE_INPUT_SUSPEND_GET,
						  UKE_XM_UVDM_STATE, &phase);
		if (ret)
			return ret;
		if (phase != UKE_XM_UVDM_CONNECT)
			return phase ? -EACCES : -EAGAIN;
		ret = qcom_battmgr_uke_status_read(battmgr, &obs, UKE_INPUT_SUSPEND_GET,
						  UKE_XM_ADAPTER_SVID, &svid);
		if (ret)
			return ret;
		if (svid != UKE_XM_MIFC_SVID)
			return svid ? -EACCES : -EAGAIN;
		ret = qcom_battmgr_uke_status_read(battmgr, &obs, UKE_INPUT_SUSPEND_GET,
						  UKE_XM_ADAPTER_ID, &id);
		if (ret || !id)
			return ret ?: -EAGAIN;
	}

	ret = qcom_battmgr_uke_protection_read(battmgr, &protection);
	if (ret || protection.moisture)
		return ret ?: -EACCES;
	ret = qcom_battmgr_uke_oem_status_read(battmgr, UKE_INPUT_SUSPEND_GET,
					       UKE_XM_CC_SHORT_VBUS, &fault);
	if (ret || fault)
		return ret ?: -EACCES;
	ret = qcom_battmgr_uke_status_read(battmgr, &obs, BATTMGR_USB_PROPERTY_GET,
					   USB_ONLINE, &online);
	if (ret || online != 1)
		return ret ?: -ENOLINK;

	spin_lock_irqsave(&tx->lock, flags);
	ret = qcom_battmgr_uke_observation_check(battmgr, &obs);
	if (!ret && (tx->mifc_uncertain || battmgr->protection.wet_latched ||
		     battmgr->protection.faults || battmgr->protection.inhibit_uncertain))
		ret = -EACCES;
	if (!ret && attachment) {
		attachment->instance = obs.instance;
		attachment->firmware = obs.firmware;
		attachment->source = obs.source;
	}
	spin_unlock_irqrestore(&tx->lock, flags);
	return ret;
}

int qcom_battmgr_uke_mifc_ready(struct device *pmic,
			      struct uke_mifc_attachment *attachment)
{
	struct qcom_battmgr *battmgr;
	struct device *supplier;
	int ret = -EAGAIN;

	if (!pmic || !of_machine_is_compatible("xiaomi,uke") ||
	    !of_machine_is_compatible("qcom,sm7675") ||
	    !of_device_is_compatible(pmic->of_node, "xiaomi,uke-typec-pmic-glink"))
		return -EOPNOTSUPP;
	/* Match the CC reader's lifetime and nonblocking lock order. */
	if (!device_trylock(pmic))
		return -EAGAIN;
	supplier = device_find_child(pmic, &qcom_battmgr_driver.driver,
				     qcom_battmgr_uke_match_supplier);
	if (supplier && device_trylock(supplier)) {
		battmgr = dev_get_drvdata(supplier);
		if (supplier->driver == &qcom_battmgr_driver.driver && battmgr &&
		    battmgr->variant == QCOM_BATTMGR_UKE && mutex_trylock(&battmgr->lock)) {
			ret = qcom_battmgr_uke_mifc_preflight(battmgr, attachment);
			mutex_unlock(&battmgr->lock);
		}
		device_unlock(supplier);
	}
	put_device(supplier);
	device_unlock(pmic);
	return ret;
}
EXPORT_SYMBOL_GPL(qcom_battmgr_uke_mifc_ready);
#endif

static int qcom_battmgr_uke_read_cc(struct device *dev, u32 *orientation)
{
	struct qcom_battmgr *battmgr;
	u32 value;
	int ret = -ENODEV;

	if (!device_trylock(dev))
		return -EAGAIN;
	if (dev->driver != &qcom_battmgr_driver.driver)
		goto unlock;
	battmgr = dev_get_drvdata(dev);
	if (!battmgr || battmgr->variant != QCOM_BATTMGR_UKE)
		goto unlock;
	ret = -EAGAIN;
	if (!mutex_trylock(&battmgr->lock))
		goto unlock;
	ret = qcom_battmgr_uke_oem_status_read(battmgr, UKE_INPUT_SUSPEND_GET,
					     UKE_XM_CC_ORIENTATION, &value);
	mutex_unlock(&battmgr->lock);
	if (!ret && value > 2)
		ret = -EPROTO;
	if (!ret)
		*orientation = value;

unlock:
	device_unlock(dev);
	return ret;
}

int qcom_battmgr_uke_read_cc_orientation(struct device *pmic, u32 *orientation)
{
	struct device *supplier;
	int ret = -EAGAIN;

	if (!orientation)
		return -EINVAL;
	if (!IS_ENABLED(CONFIG_BATTERY_QCOM_BATTMGR_UKE_OEM_STATUS) ||
	    !of_machine_is_compatible("xiaomi,uke") ||
	    !of_machine_is_compatible("qcom,sm7675") ||
	    !of_device_is_compatible(pmic->of_node, "xiaomi,uke-typec-pmic-glink"))
		return -EOPNOTSUPP;
	/* The PMIC GLINK parent owns auxiliary device storage through devres. */
	if (!device_trylock(pmic))
		return -EAGAIN;
	supplier = device_find_child(pmic, &qcom_battmgr_driver.driver,
				     qcom_battmgr_uke_match_supplier);
	if (supplier) {
		ret = qcom_battmgr_uke_read_cc(supplier, orientation);
		put_device(supplier);
	}
	device_unlock(pmic);
	return ret;
}
EXPORT_SYMBOL_GPL(qcom_battmgr_uke_read_cc_orientation);

static int qcom_battmgr_uke_read_live_voltage(struct device *dev, int *voltage_uv)
{
	struct qcom_battmgr_uke_transaction *tx;
	struct qcom_battmgr *battmgr;
	struct power_supply *battery = NULL;
	union power_supply_propval voltage;
	unsigned long flags;
	u32 generation;
	int ret = -ENODEV;

	if (!device_trylock(dev))
		return -EAGAIN;
	/* Keep the driver and the committed power supply bound during the read. */
	if (dev->driver != &qcom_battmgr_driver.driver)
		goto unlock;
	battmgr = dev_get_drvdata(dev);
	if (!battmgr || battmgr->variant != QCOM_BATTMGR_UKE)
		goto unlock;

	tx = &battmgr->transaction;
	spin_lock_irqsave(&tx->lock, flags);
	generation = tx->generation;
	if (qcom_battmgr_uke_can_publish(battmgr, generation))
		battery = battmgr->bat_psy;
	spin_unlock_irqrestore(&tx->lock, flags);
	if (!battery) {
		ret = -EAGAIN;
		goto unlock;
	}

	ret = qcom_battmgr_uke_get_pack_meter(battery, POWER_SUPPLY_PROP_VOLTAGE_NOW,
					    &voltage);
	if (ret)
		goto unlock;
	spin_lock_irqsave(&tx->lock, flags);
	if (!qcom_battmgr_uke_can_publish(battmgr, generation) || battmgr->bat_psy != battery)
		ret = -ESTALE;
	else if (voltage.intval <= 0)
		ret = -ENODATA;
	else
		*voltage_uv = voltage.intval;
	spin_unlock_irqrestore(&tx->lock, flags);

unlock:
	device_unlock(dev);
	return ret;
}

int qcom_battmgr_uke_read_pack_voltage_uv(int *voltage_uv)
{
	struct platform_device *parent;
	struct device_node *node;
	struct device *supplier;
	int ret = -ENODEV;

	if (!voltage_uv)
		return -EINVAL;
	if (!of_machine_is_compatible("xiaomi,uke") || !of_machine_is_compatible("qcom,sm7675"))
		return -ENODEV;

	node = of_find_node_by_path("/pmic-glink");
	if (!node)
		return -ENODEV;
	parent = of_device_is_compatible(node, "xiaomi,uke-typec-pmic-glink") ?
		 of_find_device_by_node(node) : NULL;
	of_node_put(node);
	if (!parent)
		return -ENODEV;

	/* PMIC GLINK owns the auxiliary device storage through parent devres. */
	if (!device_trylock(&parent->dev)) {
		ret = -EAGAIN;
		goto put_parent;
	}
	supplier = device_find_child(&parent->dev, &qcom_battmgr_driver.driver,
				     qcom_battmgr_uke_match_supplier);
	if (supplier) {
		ret = qcom_battmgr_uke_read_live_voltage(supplier, voltage_uv);
		put_device(supplier);
	}
	device_unlock(&parent->dev);

put_parent:
	put_device(&parent->dev);
	return ret;
}
EXPORT_SYMBOL_GPL(qcom_battmgr_uke_read_pack_voltage_uv);

module_auxiliary_driver(qcom_battmgr_driver);

MODULE_DESCRIPTION("Qualcomm PMIC GLINK battery manager driver");
MODULE_LICENSE("GPL");
MODULE_IMPORT_NS("IIO_CONSUMER");
