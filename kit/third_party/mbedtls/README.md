# Mbed TLS for the kit

The TLS library behind `"tls": true` in gateway.json (docs/mqtt.md, "TLS"). Only a program built
with `#define HK_TLS` before `#include "hk.h"` uses it; build.ps1 always links the three libraries,
and a program that calls nothing in them gets nothing from them.

| | |
|---|---|
| Version | Mbed TLS 3.6.8 (released 2026-11-16), the 3.6 LTS branch |
| Source | `mbedtls-3.6.8.tar.bz2` from https://github.com/Mbed-TLS/mbedtls/releases/tag/mbedtls-3.6.8 |
| SHA-256 of the tarball | `bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b` (as in the release's sumfile) |
| Licence | Apache-2.0 OR GPL-2.0-or-later, your choice (LICENSE) |
| Support | the 3.6 branch gets fixes until 2027-03-28; after that, move to the 4.x LTS (a different API) |

## What is here

- `include/mbedtls`, `include/psa`: the release's public headers, unchanged.
- `include/hk_mbedtls_config.h`: our configuration (`MBEDTLS_CONFIG_FILE`): a TLS 1.2 and 1.3 client,
  ECDHE key exchange, AES-GCM and ChaCha20-Poly1305, certificates signed with RSA or ECDSA, SNI,
  random numbers from the kernel (getrandom, else /dev/urandom), date checks. No server side, no
  file system in the library (the kit reads the CA file itself), no threads.
- `lib/libmbedcrypto.a`, `lib/libmbedx509.a`, `lib/libmbedtls.a`: built from that tarball with
  SKTool's ARM compiler and the same flags as build.ps1 (`-O2 -march=armv7-a -mfpu=neon-vfpv4
  -mfloat-abi=hard`).

A TLS program is about 310 KB bigger than the same program without TLS (the gateway example:
477,680 bytes without, 789,344 with).

## Building the libraries again

For a new 3.6.x release, or after a change to `hk_mbedtls_config.h` (the headers and the
libraries must come from the same configuration):

```powershell
.\tools\Build-MbedTls.ps1 -Tarball C:\path\to\mbedtls-3.6.9.tar.bz2
```

Check the tarball's SHA-256 against the release's sumfile first. The script unpacks it into a
new folder under %TEMP%, copies the headers and LICENSE here, compiles the library sources with
SKTool's compiler (it runs none of the release's own scripts), writes the three libraries and
deletes its folder. Then build every example again and update the version above.
