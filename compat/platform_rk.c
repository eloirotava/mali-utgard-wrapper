// SPDX-License-Identifier: GPL-2.0
/*
 * platform_rk.c - unified mainline Device Tree platform glue for ARM Mali
 * Utgard r7p0 (Rockchip RK3228/RK3229 Mali-400, Amlogic Meson GXBB/GXL
 * Mali-450 MP3, and generic arm,mali-400 / arm,mali-450 DT nodes).
 *
 * Binds directly to the mainline OF platform_device so power domains (genpd),
 * regulators ("mali-supply"), clocks ("bus", "core"), shared reset lines,
 * IRQs, and 32-bit DMA configuration work with zero DTB modifications.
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

static unsigned long vw_gpu_hz;
module_param(vw_gpu_hz, ulong, 0644);
MODULE_PARM_DESC(vw_gpu_hz, "Override Mali core clock in Hz (0 = keep current / safe SoC default)");

int mali_platform_device_init(struct platform_device *pdev);
int mali_platform_device_deinit(struct platform_device *pdev);

struct vw_dt_mali {
	struct regulator *reg;
	struct clk *bus_clk;
	struct clk *core_clk;
	struct reset_control *rst;
	bool pm_enabled;
};

static struct vw_dt_mali dt_mali_ctx;

static void vw_mali_utilization_cb(struct mali_gpu_utilization_data *data)
{
	(void)data;
}

int mali_platform_device_init(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node;
	bool is_meson = np && (of_device_is_compatible(np, "amlogic,meson-gxl-mali") ||
			       of_device_is_compatible(np, "amlogic,meson-gxbb-mali"));
	struct mali_gpu_device_data gpu_data = {
		.shared_mem_size	= 256 * 1024 * 1024,
		.fb_start		= 0x0,
		.fb_size		= 0xfffff000,
		.max_job_runtime	= 60000,
		.control_interval	= 1000,
		.pmu_switch_delay	= 0xffff,
		.utilization_callback	= vw_mali_utilization_cb,
	};
	unsigned long target_hz = vw_gpu_hz;
	int err;

	if (is_meson) {
		/* Amlogic GXBB/GXL Mali-450 MP3 PMU domain map (matches Lima) */
		gpu_data.pmu_domain_config[0]  = 0x1; /* GP */
		gpu_data.pmu_domain_config[1]  = 0x2; /* PP0 */
		gpu_data.pmu_domain_config[2]  = 0x4; /* PP1 */
		gpu_data.pmu_domain_config[3]  = 0x4; /* PP2 */
		gpu_data.pmu_domain_config[9]  = 0x1; /* L20 (GP) */
		gpu_data.pmu_domain_config[10] = 0x2; /* L21 (PP0-2) */
	}

	memset(&dt_mali_ctx, 0, sizeof(dt_mali_ctx));

	if (!dev->dma_mask)
		dev->dma_mask = &dev->coherent_dma_mask;
	dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));

	dt_mali_ctx.reg = regulator_get_optional(dev, "mali");
	if (IS_ERR(dt_mali_ctx.reg)) {
		dt_mali_ctx.reg = NULL;
	} else {
		err = regulator_enable(dt_mali_ctx.reg);
		if (err)
			goto err_reg_put;
	}

	dt_mali_ctx.bus_clk = clk_get(dev, "bus");
	if (IS_ERR(dt_mali_ctx.bus_clk)) {
		dt_mali_ctx.bus_clk = NULL;
	} else {
		err = clk_prepare_enable(dt_mali_ctx.bus_clk);
		if (err)
			goto err_reg_dis;
	}

	dt_mali_ctx.core_clk = clk_get(dev, "core");
	if (IS_ERR(dt_mali_ctx.core_clk))
		dt_mali_ctx.core_clk = clk_get(dev, "clk_mali");
	if (IS_ERR(dt_mali_ctx.core_clk)) {
		dt_mali_ctx.core_clk = NULL;
	} else {
		/*
		 * Enable core_clk *before* clk_set_rate(): Amlogic Meson GX
		 * uses a synchronous glitch-free mux (mali_0 / mali_1) with
		 * CLK_SET_RATE_GATE that locks up if switched while gated off!
		 */
		if (!is_meson && clk_get_rate(dt_mali_ctx.core_clk) == 0)
			clk_set_rate(dt_mali_ctx.core_clk, 300000000UL);
		err = clk_prepare_enable(dt_mali_ctx.core_clk);
		if (err)
			goto err_bus_clk;
		if (target_hz) {
			err = clk_set_rate(dt_mali_ctx.core_clk, target_hz);
			if (err)
				dev_warn(dev, "clk_set_rate(%lu) returned %d\n",
					 target_hz, err);
		}
	}

	dt_mali_ctx.rst = of_reset_control_array_get_optional_shared(np);
	if (IS_ERR(dt_mali_ctx.rst))
		dt_mali_ctx.rst = NULL;
	if (dt_mali_ctx.rst) {
		err = reset_control_deassert(dt_mali_ctx.rst);
		if (err)
			goto err_rst_put;
	}

	kfree(dev->platform_data);
	dev->platform_data = NULL;
	err = platform_device_add_data(pdev, &gpu_data, sizeof(gpu_data));
	if (err)
		goto err_rst_assert;

	/*
	 * Force initial runtime status to RPM_SUSPENDED while runtime PM is
	 * still disabled: that guarantees mali_pm_init_begin() ->
	 * pm_runtime_get_sync() transitions RPM_SUSPENDED -> RPM_ACTIVE and
	 * invokes mali_driver_runtime_resume() (setting mali_pm_runtime_active
	 * and resetting the Mali PMU) right after mali_pm_initialize().
	 */
	pm_runtime_set_suspended(dev);
	pm_runtime_set_autosuspend_delay(dev, 1000);
	pm_runtime_use_autosuspend(dev);
	pm_runtime_enable(dev);
	dt_mali_ctx.pm_enabled = true;

	dev_info(dev, "vendorwrap: Mali Utgard r7p0 bound (%s, core=%lu Hz)\n",
		 is_meson ? "Meson Mali-450" : "DT",
		 dt_mali_ctx.core_clk ? clk_get_rate(dt_mali_ctx.core_clk) : 0UL);
	return 0;

err_rst_assert:
	if (dt_mali_ctx.rst)
		reset_control_assert(dt_mali_ctx.rst);
err_rst_put:
	if (dt_mali_ctx.rst) {
		reset_control_put(dt_mali_ctx.rst);
		dt_mali_ctx.rst = NULL;
	}
	if (dt_mali_ctx.core_clk) {
		clk_disable_unprepare(dt_mali_ctx.core_clk);
		clk_put(dt_mali_ctx.core_clk);
		dt_mali_ctx.core_clk = NULL;
	}
err_bus_clk:
	if (dt_mali_ctx.bus_clk) {
		clk_disable_unprepare(dt_mali_ctx.bus_clk);
		clk_put(dt_mali_ctx.bus_clk);
		dt_mali_ctx.bus_clk = NULL;
	}
err_reg_dis:
	if (dt_mali_ctx.reg)
		regulator_disable(dt_mali_ctx.reg);
err_reg_put:
	if (dt_mali_ctx.reg) {
		regulator_put(dt_mali_ctx.reg);
		dt_mali_ctx.reg = NULL;
	}
	return err;
}

int mali_platform_device_deinit(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;

	if (dt_mali_ctx.pm_enabled) {
		/*
		 * Disable runtime PM *before* clearing autosuspend so the PM
		 * core never invokes mali_driver_runtime_suspend() after
		 * mali_terminate_subsystems() has freed pm_lock_exec.
		 */
		pm_runtime_disable(dev);
		pm_runtime_dont_use_autosuspend(dev);
		pm_runtime_set_suspended(dev);
		dt_mali_ctx.pm_enabled = false;
	}
	if (dt_mali_ctx.rst) {
		reset_control_assert(dt_mali_ctx.rst);
		reset_control_put(dt_mali_ctx.rst);
		dt_mali_ctx.rst = NULL;
	}
	if (dt_mali_ctx.core_clk) {
		clk_disable_unprepare(dt_mali_ctx.core_clk);
		clk_put(dt_mali_ctx.core_clk);
		dt_mali_ctx.core_clk = NULL;
	}
	if (dt_mali_ctx.bus_clk) {
		clk_disable_unprepare(dt_mali_ctx.bus_clk);
		clk_put(dt_mali_ctx.bus_clk);
		dt_mali_ctx.bus_clk = NULL;
	}
	if (dt_mali_ctx.reg) {
		regulator_disable(dt_mali_ctx.reg);
		regulator_put(dt_mali_ctx.reg);
		dt_mali_ctx.reg = NULL;
	}
	return 0;
}
