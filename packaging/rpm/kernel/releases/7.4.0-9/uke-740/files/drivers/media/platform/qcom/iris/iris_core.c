// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2022-2024 Qualcomm Innovation Center, Inc. All rights reserved.
 */

#include <linux/pm_runtime.h>

#include "iris_core.h"
#include "iris_firmware.h"
#include "iris_state.h"
#include "iris_vpu_common.h"

void iris_core_deinit(struct iris_core *core)
{
	bool running;
	int ret, error;

	ret = pm_runtime_resume_and_get(core->dev);

	mutex_lock(&core->lock);
	if (ret < 0) {
		dev_err(core->dev, "resume for shutdown failed: %d; retaining resources\n", ret);
		if (core->state != IRIS_CORE_DEINIT)
			core->state = IRIS_CORE_ERROR;
		goto unlock;
	}
	if (core->state != IRIS_CORE_DEINIT) {
		running = core->fw_loaded;
		error = iris_fw_unload(core);
		if (error) {
			dev_err(core->dev, "firmware shutdown failed: %d; retaining resources\n", error);
			core->state = IRIS_CORE_ERROR;
			goto unlock;
		}

		if (running || core->fw_memory) {
			error = iris_vpu_power_off(core);
			if (error) {
				dev_err(core->dev, "power off failed: %d; retaining resources\n", error);
				core->state = IRIS_CORE_ERROR;
				goto unlock;
			}
		}

		error = iris_hfi_queues_deinit(core);
		core->state = error ? IRIS_CORE_ERROR : IRIS_CORE_DEINIT;
	}
unlock:
	mutex_unlock(&core->lock);

	if (!ret)
		pm_runtime_put_sync(core->dev);
}

static int iris_wait_for_system_response(struct iris_core *core)
{
	int ret;

	if (core->state == IRIS_CORE_ERROR)
		return -EIO;

	ret = wait_for_completion_timeout(&core->core_init_done,
					  msecs_to_jiffies(HW_RESPONSE_TIMEOUT_VALUE));
	if (!ret) {
		core->state = IRIS_CORE_ERROR;
		return -ETIMEDOUT;
	}

	return 0;
}

int iris_core_init(struct iris_core *core)
{
	int ret, error;

	mutex_lock(&core->lock);
	if (core->removing) {
		ret = -ENODEV;
		goto exit;
	} else if (core->state == IRIS_CORE_INIT) {
		ret = 0;
		goto exit;
	} else if (core->state == IRIS_CORE_ERROR) {
		ret = -EINVAL;
		goto error;
	}

	core->state = IRIS_CORE_INIT;

	ret = iris_hfi_queues_init(core);
	if (ret)
		goto error;

	ret = iris_vpu_power_on(core);
	if (ret)
		goto error_queue_deinit;

	ret = iris_fw_load(core);
	if (ret)
		goto error_unload_fw;
	core->iris_firmware_data->init_hfi_ops(core);

	ret = iris_vpu_boot_firmware(core);
	if (ret)
		goto error_unload_fw;

	ret = iris_vpu_switch_to_hwmode(core);
	if (ret)
		goto error_unload_fw;

	iris_vpu_enable_irq(core);

	ret = iris_hfi_core_init(core);
	if (ret)
		goto error_unload_fw;

	mutex_unlock(&core->lock);

	return iris_wait_for_system_response(core);

error_unload_fw:
	error = iris_fw_unload(core);
	if (error) {
		dev_err(core->dev, "firmware shutdown failed: %d; retaining resources\n", error);
		core->state = IRIS_CORE_ERROR;
		ret = error;
		goto exit;
	}
	error = iris_vpu_power_off(core);
	if (error) {
		ret = error;
		goto error;
	}
error_queue_deinit:
	error = iris_hfi_queues_deinit(core);
	if (error)
		ret = error;
error:
	core->state = core->fw_loaded || core->fw_memory ? IRIS_CORE_ERROR : IRIS_CORE_DEINIT;
exit:
	mutex_unlock(&core->lock);

	return ret;
}
