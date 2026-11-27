/* SPDX-License-Identifier: GPL-2.0 */
/*
 * compat.h - force-included (-include) before every Mali Utgard r7p0 file.
 * Keeps vendor/ 100% untouched on Linux 6.x / 7.x.
 */
#ifndef WRAPPER_COMPAT_H
#define WRAPPER_COMPAT_H

#include <linux/version.h>
#include <linux/ctype.h>
#include <linux/platform_device.h>
#include <linux/uaccess.h>
#include <vendorwrap/legacy_api.h>
#include <vendorwrap/dma_compat.h>
#include <vendorwrap/mm_compat.h>

/*
 * Mainline Lima DT nodes use lowercase interrupt-names ("gp", "gpmmu",
 * "pp0", "ppmmu0", ...), whereas Mali Utgard r7p0 queries "IRQGP",
 * "IRQGPMMU", "IRQPP0", etc. Try the vendor name first (via vendorwrap's
 * DT IRQ shim), then strip "IRQ" and lowercase so unmodified vendor code
 * binds directly to mainline DT nodes.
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
 * Vendor tree replaced vm_insert_pfn() with vmf_insert_pfn() while keeping
 * `if (0 != ret)` error checks, whereas vmf_insert_pfn() returns
 * VM_FAULT_NOPAGE (0x100) on success! Bridge back to 0-on-success semantics.
 */
#undef vmf_insert_pfn
#define vmf_insert_pfn(vma, addr, pfn) \
	((__force vm_fault_t)vw_vm_insert_pfn((vma), (addr), (pfn)))

#endif /* WRAPPER_COMPAT_H */
