// SPDX-License-Identifier: GPL-2.0
/*
 * platform_rk.c - mainline Device Tree platform glue for Mali-400 Utgard
 * on Rockchip RK3228/RK3229 (and generic arm,mali-400 / arm,mali-450 nodes).
 *
 * Binds directly to the mainline `gpu@20000000` OF platform_device so the
 * kernel's generic power domain (RK3228_PD_GPU), regulator ("mali-supply"),
 * clocks ("bus", "core"), reset line, and DMA configuration work with zero
 * DTB modifications.
 */
#include "compat.h"
#include <linux/clk.h>
#include <linux/dma-mapping.h>
#include <linux/err.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>
#include <linux/regulator/consumer.h>
#include <linux/reset.h>
#include <linux/slab.h>

#include <linux/mali/mali_utgard.h>
#include "mali_kernel_common.h"
#include "mali_osk.h"

int mali_platform_device_init(struct platform_device *pdev);
int mali_platform_device_deinit(struct platform_device *pdev);

struct vw_rk_mali {
	struct regulator *reg;
	struct clk *bus_clk;
	struct clk *core_clk;
	struct reset_control *rst;
	bool pm_enabled;
};

static struct vw_rk_mali rk_mali_ctx;

static void vw_mali_utilization_cb(struct mali_gpu_utilization_data *data)
{
	(void)data;
}

static struct mali_gpu_device_data rk_mali_gpu_data = {
	.shared_mem_size	= 256 * 1024 * 1024,
	.fb_start		= 0x0,
	.fb_size		= 0xfffff000,
	.max_job_runtime	= 60000,
	.control_interval	= 1000,
	.utilization_callback	= vw_mali_utilization_cb,
};

int mali_platform_device_init(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	int err;

	memset(&rk_mali_ctx, 0, sizeof(rk_mali_ctx));

	if (!dev->dma_mask)
		dev->dma_mask = &dev->coherent_dma_mask;
	dev->coherent_dma_mask = DMA_BIT_MASK(32);

	rk_mali_ctx.reg = regulator_get_optional(dev, "mali");
	if (IS_ERR(rk_mali_ctx.reg)) {
		rk_mali_ctx.reg = NULL;
	} else {
		err = regulator_enable(rk_mali_ctx.reg);
		if (err)
			goto err_reg_put;
	}

	rk_mali_ctx.bus_clk = clk_get(dev, "bus");
	if (IS_ERR(rk_mali_ctx.bus_clk)) {
		rk_mali_ctx.bus_clk = NULL;
	} else {
		err = clk_prepare_enable(rk_mali_ctx.bus_clk);
		if (err)
			goto err_reg_dis;
	}

	rk_mali_ctx.core_clk = clk_get(dev, "core");
	if (IS_ERR(rk_mali_ctx.core_clk))
		rk_mali_ctx.core_clk = clk_get(dev, "clk_mali");
	if (IS_ERR(rk_mali_ctx.core_clk)) {
		rk_mali_ctx.core_clk = NULL;
	} else {
		if (clk_get_rate(rk_mali_ctx.core_clk) == 0)
			clk_set_rate(rk_mali_ctx.core_clk, 300000000);
		err = clk_prepare_enable(rk_mali_ctx.core_clk);
		if (err)
			goto err_bus_clk;
	}

	rk_mali_ctx.rst = reset_control_get_optional_exclusive(dev, NULL);
	if (IS_ERR(rk_mali_ctx.rst))
		rk_mali_ctx.rst = NULL;
	if (rk_mali_ctx.rst)
		reset_control_deassert(rk_mali_ctx.rst);

	err = platform_device_add_data(pdev, &rk_mali_gpu_data,
				       sizeof(rk_mali_gpu_data));
	if (err)
		goto err_core_clk;

	/*
	 * Enable runtime PM without forcing synchronous resume here:
	 * mali_initialize_subsystems() calls mali_pm_init_begin() ->
	 * pm_runtime_get_sync() right after mali_pm_initialize(), powering on
	 * the RK3228_PD_GPU genpd in the exact order Mali expects.
	 */
	pm_runtime_set_autosuspend_delay(dev, 1000);
	pm_runtime_use_autosuspend(dev);
	pm_runtime_enable(dev);
	rk_mali_ctx.pm_enabled = true;

	dev_info(dev, "vendorwrap: Mali Utgard r7p0 bound to mainline DT node\n");
	return 0;

err_core_clk:
	if (rk_mali_ctx.rst) {
		reset_control_put(rk_mali_ctx.rst);
		rk_mali_ctx.rst = NULL;
	}
	if (rk_mali_ctx.core_clk) {
		clk_disable_unprepare(rk_mali_ctx.core_clk);
		clk_put(rk_mali_ctx.core_clk);
		rk_mali_ctx.core_clk = NULL;
	}
err_bus_clk:
	if (rk_mali_ctx.bus_clk) {
		clk_disable_unprepare(rk_mali_ctx.bus_clk);
		clk_put(rk_mali_ctx.bus_clk);
		rk_mali_ctx.bus_clk = NULL;
	}
err_reg_dis:
	if (rk_mali_ctx.reg)
		regulator_disable(rk_mali_ctx.reg);
err_reg_put:
	if (rk_mali_ctx.reg) {
		regulator_put(rk_mali_ctx.reg);
		rk_mali_ctx.reg = NULL;
	}
	return err;
}

int mali_platform_device_deinit(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;

	if (rk_mali_ctx.pm_enabled) {
		/*
		 * Disable runtime PM *before* clearing autosuspend so the PM
		 * core never invokes mali_driver_runtime_suspend() after
		 * mali_terminate_subsystems() has freed pm_lock_exec.
		 */
		pm_runtime_disable(dev);
		pm_runtime_dont_use_autosuspend(dev);
		pm_runtime_set_suspended(dev);
		rk_mali_ctx.pm_enabled = false;
	}
	if (rk_mali_ctx.rst) {
		reset_control_put(rk_mali_ctx.rst);
		rk_mali_ctx.rst = NULL;
	}
	if (rk_mali_ctx.core_clk) {
		clk_disable_unprepare(rk_mali_ctx.core_clk);
		clk_put(rk_mali_ctx.core_clk);
		rk_mali_ctx.core_clk = NULL;
	}
	if (rk_mali_ctx.bus_clk) {
		clk_disable_unprepare(rk_mali_ctx.bus_clk);
		clk_put(rk_mali_ctx.bus_clk);
		rk_mali_ctx.bus_clk = NULL;
	}
	if (rk_mali_ctx.reg) {
		regulator_disable(rk_mali_ctx.reg);
		regulator_put(rk_mali_ctx.reg);
		rk_mali_ctx.reg = NULL;
	}
	return 0;
}
