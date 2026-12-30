# libpgm2

Headless C++20 emulator library, C API, and Python `ctypes` bindings for IGS PGM2 hardware (targeting *Oriental Legend 2* / `orleg2_104cn`), built for high-throughput reinforcement learning.

## What You Get

- **Dynarmic A32 JIT execution**: Runs the ARM946E-S (ARMv5TE + Thumb) CPU via `dynarmic` with an absolute-offset page table and a `PreCodeReadHook` privileged-instruction trap layer (`MSR`/`MRS`/`LDM^`/`STM^`/`SUBS PC`).
- **O(1) snapshot resets**: All mutable machine state (`Pgm2MachineState`, ~0.68 MB) is trivially copyable for sub-millisecond `memcpy` resets, with import support for MAME 0.264 `.sta` savestates and compact `.pgm2snap` snapshots.
- **RL bridge & GIL-free vectorized pool**: Includes `Orleg2Bridge` (568-byte structured RAM observation packer, discrete combat/macro action runner, raw button stepping) and `Pgm2VecPool` (persistent C++ thread pool where each worker thread shares one `Pgm2JitRuntime` across many environments via 160-page zero-copy switching).
- **On-demand 2D software rasterizer**: Renders `448x224` BGRA32 frames or `4x4` pooled `3x56x112` RGB tensors only when vision is enabled; pure-RAM stepping skips rendering completely.
- **Zero-dependency Python bindings**: `python/libpgm2` wraps `libpgm2_capi.so` with `ctypes` and `numpy`.

## Build

Prerequisites: CMake >= 3.20, a C++20 compiler (`g++` or `clang++`), `ninja` (or `make`), `zlib` development headers, and `git`.

```bash
# 1. Fetch pinned Dynarmic (yuzu-mirror/dynarmic)
./scripts/fetch_dynarmic.sh

# 2. Configure & build libpgm2_capi.so and test binaries
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j

# 3. Run offline unit tests (no ROM required)
ctest --test-dir build --output-on-failure
```

Install the Python bindings in editable mode:

```bash
pip install -e .
```

## Quick Usage (Python)

`libpgm2` looks for the compiled library in `$LIBPGM2_SO` or `<repo>/build/libpgm2_capi.so`.

```python
from libpgm2 import LibPgm2VecPool

pool = LibPgm2VecPool(
    num_envs=8,
    num_threads=8,
    rom_zip="/path/to/orleg2.zip",
    state_dir="/path/to/states",   # contains <slot>.sta or <slot>.pgm2snap
    use_vision=False,
)

obs_list = pool.load_batch(["my_slot"] * 8, [0] * 8)
for _ in range(100):
    obs_list = pool.step_batch([4] * 8, repeat_frames=4)  # action 4 = move right

print(obs_list[0].stage_tick, obs_list[0].hp, obs_list[0].world_x)
pool.close()
```

For single-environment usage, use `LibPgm2Bridge` (`step`, `step_raw`, `load_state`, `save_state`, `get_rgb_frame`, `get_vision_rgb_56x112`). See `examples/bench_pool.py` for a runnable benchmark script.

## C API

Link against `libpgm2_capi.so` and include `src/c_api.hpp`. All public entry points use `extern "C"` opaque handles (`Pgm2RomHandle`, `Pgm2BridgeHandle`, `Pgm2PoolHandle`) with thread-local error reporting via `pgm2_last_error()`.

## Tests

- **Offline unit tests (no ROM needed)**:
  ```bash
  ./build/test_unit
  python3 tests/test_python_binding.py
  ```
- **ROM-backed boot & combat benchmarks** (requires your own `orleg2.zip` and savestates):
  ```bash
  ./build/test_boot /path/to/orleg2.zip 900 1
  ./build/test_combat_diff /path/to/orleg2.zip /path/to/states --bench <slot> 250
  ```

## Legal & ROM Policy

This repository contains **no commercial game ROMs, BIOS dumps, decryption key tables, or savestate files**. You must supply legally obtained `orleg2.zip` ROM dumps yourself.

## License

Licensed under the **BSD-3-Clause** license (see `LICENSE`). Parts of the PGM2 hardware emulation (`igs036_crypt`, `arm_aic`, `arm_cp15`, `pgm2_bus`, `rom_loader`, `pgm2_video`) are derived from BSD-3-Clause licensed source files in MAME 0.264; full attribution and dependency notices are in `THIRD_PARTY_NOTICES.md`.
