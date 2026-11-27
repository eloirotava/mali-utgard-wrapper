/* SPDX-License-Identifier: GPL-2.0 */
/*
 * compat.h - force-included (-include) before every Mali Utgard r7p0 file.
 * Keeps vendor/ 100% untouched on Linux 6.x / 7.x across Mali-400 & Mali-450.
 */
#ifndef WRAPPER_COMPAT_H
#define WRAPPER_COMPAT_H

#include <linux/version.h>
#include <linux/ctype.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/uaccess.h>
#include <vendorwrap/legacy_api.h>
#include <vendorwrap/dma_compat.h>
#include <vendorwrap/mm_compat.h>

/*
 * Mainline Lima DT nodes use lowercase interrupt-names ("gp", "gpmmu",
 * "pp", "pmu", "pp0", "ppmmu0", ...), whereas Mali Utgard r7p0 queries
 * "IRQGP", "IRQGPMMU", "IRQPP", "IRQPMU", "IRQPP0", etc.
 */
static inline struct resource *
vw_mali_get_resource_byname(struct platform_device *dev, unsigned int type,
			    const char *name)
{
	struct resource *r = vw_platform_get_resource_byname(dev, type, name);

	if (!r && type == IORESOURCE_IRQ && name && !strncmp(name, "IRQ", 3)) {
		char alt[16];
		size_t i;

		for (i = 0; i < sizeof(alt) - 1 && name[3 + i]; i++)
			alt[i] = tolower((unsigned char)name[3 + i]);
		alt[i] = '\0';
		r = vw_irq_to_resource(platform_get_irq_byname_optional(dev, alt),
				       name);
	}
	return r;
}
#undef platform_get_resource_byname
#define platform_get_resource_byname(d, t, n) \
	vw_mali_get_resource_byname((d), (t), (n))

/*
 * Mainline DT nodes list the SoC string first (e.g. "amlogic,meson-gxl-mali",
 * "arm,mali-450"), whereas mali_osk_mali.c calls of_property_read_string(np,
 * "compatible", &s) which only inspects the first string and misidentifies
 * Mali-450/470 as Mali-400! Match the generic ARM string via of_device_is_compatible.
 */
static inline int vw_mali_of_read_string(const struct device_node *np,
					 const char *propname,
					 const char **out_string)
{
	if (np && propname && !strcmp(propname, "compatible")) {
		if (of_device_is_compatible(np, "arm,mali-450")) {
			*out_string = "arm,mali-450";
			return 0;
		}
		if (of_device_is_compatible(np, "arm,mali-470")) {
			*out_string = "arm,mali-470";
			return 0;
		}
		if (of_device_is_compatible(np, "arm,mali-400")) {
			*out_string = "arm,mali-400";
			return 0;
		}
	}
	return (of_property_read_string)(np, propname, out_string);
}
#undef of_property_read_string
#define of_property_read_string(np, p, out) \
	vw_mali_of_read_string((np), (p), (out))

/*
 * Mainline DT nodes do not carry the vendor "pmu_switch_delay" property;
 * mali_osk_mali.c defaults to 0 cycles instead of 0xffff (which Lima uses to
 * prevent Mali-450 power-gate instability at clock).
 */
static inline int vw_mali_of_read_u32(const struct device_node *np,
				      const char *propname, u32 *out_value)
{
	int ret = (of_property_read_u32)(np, propname, out_value);

	if (ret && propname && !strcmp(propname, "pmu_switch_delay")) {
		*out_value = 0xffff;
		return 0;
	}
	return ret;
}
#undef of_property_read_u32
#define of_property_read_u32(np, p, out) \
	vw_mali_of_read_u32((np), (p), (out))

/*
 * Vendor tree replaced vm_insert_pfn() with vmf_insert_pfn() while keeping
 * `if (0 != ret)` error checks, whereas vmf_insert_pfn() returns
 * VM_FAULT_NOPAGE (0x100) on success! Bridge back to 0-on-success semantics.
 */
#undef vmf_insert_pfn
#define vmf_insert_pfn(vma, addr, pfn) \
	((__force vm_fault_t)vw_vm_insert_pfn((vma), (addr), (pfn)))

#endif /* WRAPPER_COMPAT_H */
