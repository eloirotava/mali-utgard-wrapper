# mali-utgard-wrapper

The ARM **Mali Utgard (Mali-400/450) kernel driver r7p0-00rel1, unmodified**,
running on current mainline Linux (6.18 `arm64` and 7.2 `armhf`) through a
compatibility layer built with
[vendorwrap](https://github.com/eloirotava/vendorwrap).

`vendor/` is the ARM driver exactly as released (GPL-2.0); its file hashes
are recorded in `.vendorwrap.sha256`. Everything that depends on the new
kernel or the board lives in `compat/` and in two small build-time patches.
One unified Device Tree wrapper binds directly to the mainline GPU node on
both Rockchip (`arm,mali-400`) and Amlogic Meson GX (`amlogic,meson-gxl-mali`,
`arm,mali-450`) with no device-tree changes.

Why: the mainline open driver (lima) exists, but the vendor's binary GLES
userspace (`libmali`) only talks to this kernel driver. This wrapper lets
that userspace run on a current kernel. `libmali` is proprietary and is
**not** included here.

## What had to change

| where | what | why |
|---|---|---|
| `compat/` | old kernel API on top of 6.18–7.2; unified DT platform glue (clocks, regulator, reset, runtime PM, Meson PMU domains) | API drift since 4.x; Linux 5.18+ dropped static `IORESOURCE_IRQ` allocation on OF platform devices |
| `patches/0001-vma-flags-and-remove.patch` | `vm_flags` setters, `vm_fault_t`, `void` platform `.remove` | mm and driver-core API changes |
| `patches/0002-pan-user-pointer.patch` | read `deferred_mem_list` from the copied arguments, not from user memory | the vendor reads a field through the user pointer after copying it; with `CONFIG_CPU_SW_DOMAIN_PAN` the kernel faults (`page domain fault`) on the first GPU job |

Platform traps no compiler reports:

1. **Privileged-Access-Never (`CONFIG_CPU_SW_DOMAIN_PAN`):** touching user
   memory outside `copy_from_user` faults on the first GPU job (`0002`).
2. **`vmf_insert_pfn` return convention (`compat.h`):** vendor code checks
   `ret != 0` instead of `ret & VM_FAULT_ERROR`; modern `vmf_insert_pfn`
   returns `VM_FAULT_NOPAGE` (`0x100`) on success, causing the fault handler
   to return `VM_FAULT_SIGBUS` to `libmali`.
3. **Multi-string DT `compatible` on Mali-450 (`compat.h`):** ARM's
   `mali_osk_mali.c` calls `of_property_read_string(np, "compatible", ...)`
   which reads only the first string (`"amlogic,meson-gxl-mali"`), missing
   `"arm,mali-450"`. Without shimming `of_device_is_compatible()`, the driver
   treats a Mali-450 as a Mali-400 (wrong L2/DLBU/broadcast layout and zero
   PMU switch delay), triggering an ARM64 `Asynchronous SError`.
4. **Amlogic Meson GX glitch-free clock mux (`platform_rk.c`):** `CLKID_MALI`
   muxes two `CLK_SET_RATE_GATE` branches (`mali_0`, `mali_1`). Calling
   `clk_set_rate()` while `core_clk` is gated off switches the synchronous
   mux with no clock edges and locks the APB bus; `clk_prepare_enable()` must
   precede `clk_set_rate()`. Likewise, wake `d00c0000.gpu`
   (`echo on > power/control`) before unloading `lima`, whose `.remove`
   reads `LIMA_PMU_STATUS` without `pm_runtime_get_sync()`.

## Results

Animated fragment-shader fractal rendered off-screen at 640x360 and read back
each frame (`NOFB=1 fbfractal`), plus `gles2_bench` geometry throughput
(16,384 triangles/frame), with the GPU clock pinned identically for both
drivers:

| board / SoC | GPU | kernel | clock | driver + userspace | fractal FPS | geometry FPS |
|---|---|---|---|---|---|---|
| RK3229 (`armhf`) | Mali-400 MP2 | 7.2.8 | 300 MHz | lima + Mesa 25.0 | 4.2 | — |
| RK3229 (`armhf`) | Mali-400 MP2 | 7.2.8 | 300 MHz | **this wrapper** + `libmali` r7p0 | **8.8** | ~60× lima |
| S905X (`arm64`) | Mali-450 MP3 | 6.18.38 | 125 MHz | lima + Mesa 25.0 | 3.5 | 78.5 |
| S905X (`arm64`) | Mali-450 MP3 | 6.18.38 | 125 MHz | **this wrapper** + `libmali` r7p0 | **7.4** | **4453.5** |
| S905X (`arm64`) | Mali-450 MP3 | 6.18.38 | 400 MHz | lima + Mesa 25.0 | 8.4 | 182.9 |
| S905X (`arm64`) | Mali-450 MP3 | 6.18.38 | 400 MHz | **this wrapper** + `libmali` r7p0 | **17.1** | **5627.5** |

On both 32-bit RK3229 and 64-bit S905X, the wrapper's read-back checksum
(`0x73c79b74`) is bit-identical to Mesa's software renderer (`llvmpipe`);
lima's (`0x3d9818f5`) differs slightly.

## Known limitations

- On this RK3229 TV box, lima logs `pp0 job timeout` on pixel-processor
  jobs when devfreq raises the GPU above 300 MHz; at 300 MHz both drivers
  run without timeouts. Keep the RK3229 GPU at or below 300 MHz for
  comparisons.
- On S905X, wake the GPU (`echo on > /sys/bus/platform/devices/d00c0000.gpu/power/control`)
  before `rmmod lima` or changing `devfreq` limits, and pass `vw_gpu_hz=...`
  at `insmod` time (`insmod mali.ko vw_gpu_hz=400000000`).
- Direct scan-out demos (`kmscube`) did not display on the RK3229 box with
  either driver; off-screen rendering works (`NOFB=1` skips `fb0` blit on
  boards with a stale `simple-framebuffer`).
- Only one GPU driver at a time.

## Build

```sh
git clone https://github.com/eloirotava/vendorwrap ../vendorwrap
ln -s ../vendorwrap vendorwrap
# 32-bit ARM (e.g. RK3229)
make KDIR=/path/to/kernel/build ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf-
# 64-bit ARM (e.g. Amlogic S905X)
make KDIR=/path/to/kernel/build ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-
sudo insmod build/mali.ko
```

`bench/gles2_bench.c` and `bench/fbfractal.c` are the test programs used
above; they load EGL/GLES with `dlopen` and run against either userspace.

## License

GPL-2.0, as the ARM driver.
