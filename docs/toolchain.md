# The toolchain

**SKTool 7.1 already ships a cross-compiler that builds for these HMIs**, so nothing has to
be downloaded. It is the one SKTool uses to compile a project's C macros.

```
C:\Program Files (x86)\SKTOOL7.1\Marco\HMI4463\tmp\bin\arm-unknown-linux-musleabihf-gcc.exe
```

GCC 6.5.0, musl libc, ARM hard-float. SKTool carries four toolchains under `Marco\`:

| Folder | Compiler | Fits |
|---|---|---|
| `HMI4463` | GCC 6.5.0, musl, **hard-float** | the SSC020A units (SK-102QS-G); the one `build.ps1` uses |
| `HMI0520` | GCC 10.3, uClibc, soft-float | another board family; untested here |
| `HMI3352` | GCC 4.7.3, glibc, soft-float, Cortex-A8 | Samkoon's TI AM335x boards; untested here |
| `X86` | mingw32 | SKTool's PC simulator |

Which board a model uses is what `tools/probe.sh` tells you (CPU, float ABI, libc).

## The two fixes

The toolchain is a Cygwin build. From plain Windows it fails in two ways, and `build.ps1`
works around both:

1. **The headers are not in the sysroot.** The libc headers (and `linux/fb.h`) are in
   `tmp\include`; `crt1.o` and `libc.a` are in
   `tmp\arm-unknown-linux-musleabihf\sysroot\usr\lib`. Without `-isystem <tmp>/include`
   the build stops at `stdio.h: No such file`.
2. **`collect2` loops forever.** `tmp\arm-unknown-linux-musleabihf\bin\ld` is a 143-byte
   Cygwin symlink stub that does not resolve outside Cygwin, and `collect2` spins at 100 %
   CPU looking for it. `-fuse-ld=bfd` plus `-B` to that folder makes it call the real
   `ld.bfd.exe`. `build.ps1` also kills the compiler after 60 s, in case.

It also passes the 8.3 short path of the toolchain folder (the driver copes badly with the
spaces in `Program Files (x86)`), and runs the compiler in the source's folder with bare
file names (Cygwin handles Windows drive paths badly). That is why an app includes the kit
relative to its own file: `#include "../../kit/hk.h"`.

The command it runs:

```
arm-unknown-linux-musleabihf-gcc -static -O2 -march=armv7-a -mfpu=neon-vfpv4 \
  -mfloat-abi=hard -Wall -fuse-ld=bfd -B<tc>/arm-unknown-linux-musleabihf/bin/ \
  --sysroot <tc>/arm-unknown-linux-musleabihf/sysroot -isystem <tc>/include \
  -I kit/third_party/mbedtls/include -o app app.c \
  -L kit/third_party/mbedtls/lib -lmbedtls -lmbedx509 -lmbedcrypto
```

The Mbed TLS libraries are always on the line; only a program built with `HK_TLS` takes anything
from them ([mqtt.md](mqtt.md), "TLS"). `tools/Build-MbedTls.ps1` builds them again from a release
tarball (`kit/third_party/mbedtls/README.md`).

## Using it

```powershell
.\build.ps1 examples\showcase\showcase.c                 # writes examples\showcase\showcase
.\build.ps1 myapp\myapp.c -Out myapp_v2                  # another output name
.\build.ps1 myapp\myapp.c -SkTool 'D:\SKTOOL7.1'          # SKTool somewhere else (or set SKTOOL_DIR)
.\build.ps1 myapp\myapp.c -Fpu neon                      # another FPU, if probe.sh says so
```

It prints the output's size and md5. **The build is deterministic**: the same source gives
the same md5, so comparing md5 sums tells you whether the unit runs what you just built.

One source file per program: the kit is header-only and every function in it is `static`,
so there is nothing else to compile or link, and functions an app does not call cost
nothing.

## Why static

The unit's userspace is glibc 2.30 armhf; this toolchain is musl. A static binary carries
its own libc and depends on nothing on the unit. The showcase (three screens, 3D, Modbus)
is 172 KB.

## Checking a binary

An ELF header that fits the SSC020A units: 32-bit little-endian, `e_machine` ARM (40),
`e_flags 0x05000400` (EABI5, hard-float), and no `PT_INTERP` program header (static). Run
on the unit, a wrong float ABI or CPU usually shows as `Illegal instruction`; a missing
`chmod 755` as `Permission denied`.

## Not covered

- Linking against the unit's own Qt (`/usr/local/qte`, Qt 4.8 QWS) would need a glibc armhf
  toolchain that matches it. Not tried: the kit draws to the framebuffer directly.
- The SoC's hardware blocks (2D blitter, video) would need SigmaStar's SDK. Not tried.
