# mali-utgard-wrapper

The ARM **Mali Utgard (Mali-400/450) kernel driver r7p0-00rel1, unmodified**,
running on current mainline Linux (7.2) through a compatibility layer built
with [vendorwrap](https://github.com/eloirotava/vendorwrap).

`vendor/` is the ARM driver exactly as released (GPL-2.0); its file hashes
are recorded in `.vendorwrap.sha256`. Everything that depends on the new
kernel or the board lives in `compat/` and in two small build-time patches.
It binds to the mainline device-tree GPU node (`arm,mali-400`,
`arm,mali-450`) with no device-tree changes.

Why: the mainline open driver (lima) exists, but the vendor's binary GLES
userspace (`libmali`) only talks to this kernel driver. This wrapper lets
that userspace run on a current kernel. `libmali` is proprietary and is
**not** included here.

## What had to change

| where | what | why |
|---|---|---|
| `compat/` | old kernel API on top of 7.2; device-tree platform glue (clocks, regulator, reset, runtime PM) | API drift since 4.x; no board file |
| `patches/0001-vma-flags-and-remove.patch` | `vm_flags` setters, `vm_fault_t`, `void` platform `.remove` | mm and driver-core API changes |
| `patches/0002-pan-user-pointer.patch` | read `deferred_mem_list` from the copied arguments, not from user memory | the vendor reads a field through the user pointer after copying it; with `CONFIG_CPU_SW_DOMAIN_PAN` the kernel faults (`page domain fault`) on the first GPU job |

The last one is a platform trap no compiler reports: the code was correct
on kernels without privileged-access-never protection.

## Results (RK3229, Mali-400 MP2, Linux 7.2.8)

Same board, GPU clock pinned to 300 MHz for both drivers, an animated
fragment-shader fractal rendered off-screen at 640x360 and read back each
frame:

| driver | userspace | FPS |
|---|---|---|
| lima (mainline) | Mesa 25.0 | 4.2 |
| **this wrapper** | ARM `libmali` r7p0 | **8.8** |

The wrapper's output is bit-identical to Mesa's software renderer
(llvmpipe) on a read-back checksum; lima's differs slightly. In a
geometry-bound test the vendor driver ran about 60 times faster than lima.

The Mali-450 (Amlogic S905X, arm64, Linux 6.18) build compiles and is
ready to test; hardware results are pending.

## Known limitations

- On this RK3229 TV box both drivers time out on pixel-processor jobs above
  300 MHz (lima logs `pp0 job timeout`); it is a board power/clock issue,
  not a driver one. Keep the GPU at or below 300 MHz.
- Direct scan-out demos (`kmscube`) did not display on this board with
  either driver; off-screen rendering works.
- Only one GPU driver at a time: block lima while testing
  (`echo "install lima /bin/false" > /etc/modprobe.d/zz-mali.conf`).

## Build

```sh
git clone https://github.com/eloirotava/vendorwrap ../vendorwrap
ln -s ../vendorwrap vendorwrap
make KDIR=/path/to/kernel/build ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf-
sudo insmod build/mali.ko
```

`bench/gles2_bench.c` and `bench/fbfractal.c` are the test programs used
above; they load EGL/GLES with `dlopen` and run against either userspace.

## License

GPL-2.0, as the ARM driver.
