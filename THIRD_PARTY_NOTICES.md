# Third-Party Notices

This project incorporates and depends on third-party open-source software under
permissive licenses. All upstream copyright notices and license conditions are
preserved below.

---

## 1. MAME 0.264 Individual Source Files (BSD-3-Clause)

MAME as a whole is licensed under GPL-2.0, while individual source files may be
available under less restrictive licenses as noted in their respective header
comments (per MAME `COPYING`). Every MAME source file ported or derived in
`libpgm2` is individually licensed under the **BSD-3-Clause** license:

| File(s) in `libpgm2` | Upstream MAME 0.264 File(s) | Upstream Copyright Holders | License |
|---|---|---|---|
| `src/igs036_crypt.hpp`, `src/igs036_crypt.cpp` | `src/mame/igs/igs036crypt.h`, `src/mame/igs/igs036crypt.cpp` | Andreas Naive, David Haywood | BSD-3-Clause |
| `src/arm_aic.hpp`, `src/arm_aic.cpp` | `src/devices/machine/atmel_arm_aic.h`, `src/devices/machine/atmel_arm_aic.cpp` | David Haywood, MetalliC | BSD-3-Clause |
| `src/arm_cp15.hpp`, `src/arm_cp15.cpp` | `src/devices/cpu/arm7/arm7.cpp` (ARM946E-S CP15/TCM) | Steve Ellenoff, R. Belmont, Ryan Holtz | BSD-3-Clause |
| `src/pgm2_bus.hpp`, `src/pgm2_bus.cpp` | `src/mame/igs/pgm2.cpp` (memory map, MCU HLE, sprite key) | David Haywood, Xing Xing, Andreas Naive | BSD-3-Clause |
| `src/rom_loader.hpp`, `src/rom_loader.cpp` | `src/mame/igs/pgm2.cpp` (`iga_u12_decode`, `iga_u16_decode`, colour decode, ROM layout) | David Haywood, Xing Xing, Andreas Naive | BSD-3-Clause |
| `src/pgm2_video.hpp`, `src/pgm2_video.cpp` | `src/mame/igs/pgm2_v.cpp` (sprite & tilemap rasterizer) | David Haywood | BSD-3-Clause |

*Trademark notice:* MAME is a registered trademark of Gregory Ember. `libpgm2` is
an independent project and is not affiliated with, endorsed by, or sponsored by
MAMEdev or any upstream copyright holder.

### BSD-3-Clause License Text (MAME `docs/legal/BSD-3-Clause`)

```text
Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are
met:

1. Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in the
   documentation and/or other materials provided with the distribution.

3. Neither the name of the copyright holder nor the names of its
   contributors may be used to endorse or promote products derived from
   this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS
IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED
TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A
PARTICULAR PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE COPYRIGHT
HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED
TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

---

## 2. Dynarmic (0BSD) and Bundled Externals

`libpgm2` uses [yuzu-mirror/dynarmic](https://github.com/yuzu-mirror/dynarmic)
(fetched via `scripts/fetch_dynarmic.sh`, not vendored into this repository) for
ARMv5TE A32/Thumb dynamic recompilation.

```text
Copyright (C) 2017 merryhime <git@mary.rs>

Permission to use, copy, modify, and/or distribute this software for
any purpose with or without fee is hereby granted.

THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN
AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT
OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
```

Bundled externals pulled with Dynarmic:
- `mcl`, `fmt`, `robin-map`, `oaknut`, `biscuit`, `zydis`, `zycore`: MIT License
- `xbyak`: BSD-3-Clause License
- `catch` (not built when `DYNARMIC_TESTS=OFF`): Boost Software License 1.0

---

## 3. zlib (zlib License)

`libpgm2` links against system `zlib` for ZIP ROM loading and `.sta` savestate
decompression, licensed under the zlib License (Copyright (C) 1995-2024
Jean-loup Gailly and Mark Adler).
