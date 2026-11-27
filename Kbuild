# Kbuild for Mali Utgard r7p0 wrapped on Linux 6.x / 7.x (unified DT mode:
# Rockchip RK3228/RK3229 Mali-400, Amlogic Meson GXBB/GXL Mali-450, etc.).
# Starts from vendor's Kbuild + platform flags; vendor/ is never edited.

CONFIG_MALI400 := m
CONFIG_MALI450 := y
CONFIG_MALI470 := y
CONFIG_MALI_DT := y
CONFIG_MALI_SHARED_INTERRUPTS := y
CONFIG_MALI_DMA_BUF_MAP_ON_ATTACH := y

# Disable legacy profiling/tracepoints & UMP; enable mainline DMA-BUF
CONFIG_MALI400_PROFILING :=
CONFIG_MALI400_INTERNAL_PROFILING :=
CONFIG_MALI400_UMP :=
CONFIG_MALI_DVFS :=
CONFIG_MALI_DEVFREQ :=
CONFIG_MALI_DMA_BUF_FENCE :=
CONFIG_SYNC :=

EXTRA_DEFINES := \
	-DCONFIG_MALI400=1 \
	-DCONFIG_MALI450=1 \
	-DCONFIG_MALI470=1 \
	-DCONFIG_MALI_DT=1 \
	-DMALI_FAKE_PLATFORM_DEVICE=1 \
	-DCONFIG_MALI_SHARED_INTERRUPTS=1 \
	-DCONFIG_MALI_DMA_BUF_MAP_ON_ATTACH=1 \
	-DHAVE_UNLOCKED_IOCTL=1

MALI_PLATFORM_FILES := compat/platform_rk.c compat/compat.c

# Pull in the vendor's own Kbuild object list & flags
include $(src)/vendor_Kbuild.inc

ccflags-y := $(filter-out -Werror -g,$(ccflags-y))
ccflags-y += -Wno-error -Wno-date-time -Wno-misleading-indentation
ccflags-y += -I$(src)/compat -I$(src)/compat/include -I$(src)/compat/include/vendorwrap/android
ccflags-y += -include $(src)/compat/compat.h
