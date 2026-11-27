// SPDX-License-Identifier: GPL-2.0
/*
 * compat.c - out-of-line shims and namespace imports for Mali Utgard r7p0.
 */
#include "compat.h"
#include <linux/module.h>

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 13, 0)
MODULE_IMPORT_NS("DMA_BUF");
#elif LINUX_VERSION_CODE >= KERNEL_VERSION(5, 16, 0)
MODULE_IMPORT_NS(DMA_BUF);
#endif
