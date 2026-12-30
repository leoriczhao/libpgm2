#!/usr/bin/env python3
"""Smoke tests for libpgm2 Python ctypes bindings.

Runs offline C API ABI & observation unpacking tests by default.
When LIBPGM2_ROM_ZIP, LIBPGM2_STATE_DIR, and LIBPGM2_TEST_SLOT are set,
also runs a live single-bridge + multi-thread pool + 2D vision smoke test.
"""

from __future__ import annotations

import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "python"))

import numpy as np

from libpgm2 import (
    FB_BYTES,
    OBS_PACKET_BYTES,
    SCREEN_H,
    SCREEN_W,
    VISION_RGB_BYTES,
    LibPgm2Bridge,
    LibPgm2VecPool,
    unpack_obs,
)
from libpgm2.bridge import _load_capi, _resolve_lib_path


def test_offline_abi_and_unpack() -> None:
    lib_path = _resolve_lib_path()
    lib = _load_capi(lib_path)
    assert lib.pgm2_obs_packet_bytes() == OBS_PACKET_BYTES == 568
    assert lib.pgm2_vision_rgb_bytes() == VISION_RGB_BYTES == 3 * 56 * 112
    assert lib.pgm2_fb_bgra_bytes() == FB_BYTES == SCREEN_W * SCREEN_H * 4

    obs = unpack_obs(bytes(OBS_PACKET_BYTES))
    assert obs.emu_frame == 0
    assert obs.enemies.shape == (12, 11)
    assert obs.projectiles.shape == (8, 7)
    assert obs.bag_slots.shape == (4, 3)
    assert obs.pickups.shape == (6, 5)
    print(f"[PASS] offline ABI & unpack_obs ({lib_path})")


def test_live_optional() -> None:
    rom_zip = os.environ.get("LIBPGM2_ROM_ZIP")
    state_dir = os.environ.get("LIBPGM2_STATE_DIR")
    slot = os.environ.get("LIBPGM2_TEST_SLOT")
    if not (rom_zip and state_dir and slot):
        print("[SKIP] live test (set LIBPGM2_ROM_ZIP, LIBPGM2_STATE_DIR, LIBPGM2_TEST_SLOT to run)")
        return

    with LibPgm2Bridge(
        rom_zip=rom_zip, state_dir=state_dir, send_pixels=True, persist_saves=False
    ) as bridge:
        obs0 = bridge.load_state(slot, warmup_frames=0)
        obs1 = bridge.step(4, repeat_frames=4)
        assert obs1.emu_frame == obs0.emu_frame + 4
        rgb = bridge.get_rgb_frame()
        vis = bridge.get_vision_rgb_56x112()
        assert rgb.shape == (SCREEN_H, SCREEN_W, 3) and rgb.dtype == np.uint8
        assert vis.shape == (3, 56, 112) and vis.dtype == np.uint8
        assert int(rgb.sum()) > 0 and int(vis.sum()) > 0

    with LibPgm2VecPool(
        4, num_threads=4, rom_zip=rom_zip, state_dir=state_dir, persist_saves=False, use_vision=True
    ) as pool:
        obs_list, vis_batch = pool.load_batch_vis([slot] * 4, [0] * 4)
        assert len(obs_list) == 4
        assert vis_batch.shape == (4, 3, 56, 112)
        obs_list2, vis_batch2 = pool.step_batch_vis([4, 9, 0, 24], repeat_frames=4)
        assert len(obs_list2) == 4
        assert vis_batch2.shape == (4, 3, 56, 112)
        assert all(o2.emu_frame == o1.emu_frame + 4 for o1, o2 in zip(obs_list, obs_list2))

    print(f"[PASS] live LibPgm2Bridge + LibPgm2VecPool + 2D vision ({slot})")


if __name__ == "__main__":
    test_offline_abi_and_unpack()
    test_live_optional()
