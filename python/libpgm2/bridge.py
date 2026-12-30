# license:BSD-3-Clause
# copyright-holders:leoric
"""ctypes bindings to libpgm2_capi.so (standalone Dynarmic A32 PGM2 emulator)."""

from __future__ import annotations

import ctypes
import os
import threading
from pathlib import Path
from typing import Optional, Sequence

import numpy as np

from .protocol import FB_BYTES, OBS_PACKET_BYTES, SCREEN_H, SCREEN_W, RawObs, unpack_obs

VISION_RGB_BYTES = 3 * 56 * 112

_c_u8_p = ctypes.POINTER(ctypes.c_uint8)
_c_int_p = ctypes.POINTER(ctypes.c_int)
_c_char_p_p = ctypes.POINTER(ctypes.c_char_p)

_LIB_LOCK = threading.Lock()
_LIB_CACHE: dict[str, ctypes.CDLL] = {}

_ROM_LOCK = threading.Lock()
_ROM_CACHE: dict[str, ctypes.c_void_p] = {}


def _resolve_lib_path(lib_path: Optional[str | Path] = None) -> Path:
    candidates: list[Path] = []
    if lib_path is not None:
        candidates.append(Path(lib_path).expanduser())
    elif os.environ.get("LIBPGM2_SO"):
        candidates.append(Path(os.environ["LIBPGM2_SO"]).expanduser())
    else:
        repo_root = Path(__file__).resolve().parents[2]
        candidates.extend(
            [
                repo_root / "build" / "libpgm2_capi.so",
                Path.cwd() / "build" / "libpgm2_capi.so",
                repo_root / "build" / "libpgm2_capi.dylib",
            ]
        )

    for p in candidates:
        if p.is_file():
            return p.resolve()

    tried = ", ".join(str(p) for p in candidates)
    raise FileNotFoundError(
        f"libpgm2 shared library not found (tried: {tried}). "
        "Build with CMake or set LIBPGM2_SO."
    )


def _resolve_rom_zip(
    rom_dir: Optional[str | Path] = None,
    rom_zip: Optional[str | Path] = None,
) -> Path:
    if rom_zip is not None:
        p = Path(rom_zip).expanduser()
    elif rom_dir is not None:
        p = Path(rom_dir).expanduser() / "orleg2.zip"
    elif os.environ.get("LIBPGM2_ROM_ZIP"):
        p = Path(os.environ["LIBPGM2_ROM_ZIP"]).expanduser()
    elif os.environ.get("PG2_ROM_DIR"):
        p = Path(os.environ["PG2_ROM_DIR"]).expanduser() / "orleg2.zip"
    else:
        raise ValueError(
            "ROM path not specified. Pass rom_zip=... or rom_dir=..., "
            "or set LIBPGM2_ROM_ZIP / PG2_ROM_DIR."
        )
    if not p.is_file():
        raise FileNotFoundError(f"ROM zip not found at {p}")
    return p.resolve()


def _resolve_state_dir(
    state_dir: Optional[str | Path] = None,
    shared_state_dir: Optional[str | Path] = None,
) -> Path:
    chosen = state_dir if state_dir is not None else shared_state_dir
    if chosen is not None:
        return Path(chosen).expanduser().resolve()
    env_val = os.environ.get("LIBPGM2_STATE_DIR") or os.environ.get("PG2_STATE_DIR")
    if env_val:
        return Path(env_val).expanduser().resolve()
    raise ValueError(
        "State directory not specified. Pass state_dir=..., "
        "or set LIBPGM2_STATE_DIR / PG2_STATE_DIR."
    )


def _load_capi(lib_path: Path) -> ctypes.CDLL:
    key = str(lib_path)
    with _LIB_LOCK:
        lib = _LIB_CACHE.get(key)
        if lib is not None:
            return lib

        lib = ctypes.CDLL(key)
        lib.pgm2_obs_packet_bytes.argtypes = []
        lib.pgm2_obs_packet_bytes.restype = ctypes.c_int

        lib.pgm2_vision_rgb_bytes.argtypes = []
        lib.pgm2_vision_rgb_bytes.restype = ctypes.c_int

        lib.pgm2_fb_bgra_bytes.argtypes = []
        lib.pgm2_fb_bgra_bytes.restype = ctypes.c_int

        lib.pgm2_last_error.argtypes = []
        lib.pgm2_last_error.restype = ctypes.c_char_p

        lib.pgm2_rom_load.argtypes = [ctypes.c_char_p]
        lib.pgm2_rom_load.restype = ctypes.c_void_p
        lib.pgm2_rom_free.argtypes = [ctypes.c_void_p]
        lib.pgm2_rom_free.restype = None

        lib.pgm2_bridge_create.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
        lib.pgm2_bridge_create.restype = ctypes.c_void_p
        lib.pgm2_bridge_destroy.argtypes = [ctypes.c_void_p]
        lib.pgm2_bridge_destroy.restype = None

        lib.pgm2_bridge_load_state.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int, _c_u8_p]
        lib.pgm2_bridge_load_state.restype = ctypes.c_int
        lib.pgm2_bridge_save_state.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int, _c_u8_p]
        lib.pgm2_bridge_save_state.restype = ctypes.c_int
        lib.pgm2_bridge_evict_slot.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
        lib.pgm2_bridge_evict_slot.restype = ctypes.c_int
        lib.pgm2_bridge_step.argtypes = [ctypes.c_void_p, ctypes.c_uint8, ctypes.c_int, _c_u8_p]
        lib.pgm2_bridge_step.restype = ctypes.c_int
        lib.pgm2_bridge_step_raw.argtypes = [
            ctypes.c_void_p, ctypes.c_uint8, ctypes.c_int, ctypes.c_int, _c_u8_p
        ]
        lib.pgm2_bridge_step_raw.restype = ctypes.c_int
        lib.pgm2_bridge_set_hp_mp.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, _c_u8_p]
        lib.pgm2_bridge_set_hp_mp.restype = ctypes.c_int
        lib.pgm2_bridge_pack_obs.argtypes = [ctypes.c_void_p, _c_u8_p]
        lib.pgm2_bridge_pack_obs.restype = ctypes.c_int
        lib.pgm2_bridge_set_vision.argtypes = [ctypes.c_void_p, ctypes.c_int]
        lib.pgm2_bridge_set_vision.restype = ctypes.c_int
        lib.pgm2_bridge_render_vision_56x112.argtypes = [ctypes.c_void_p, _c_u8_p]
        lib.pgm2_bridge_render_vision_56x112.restype = ctypes.c_int
        lib.pgm2_bridge_render_bgra_448x224.argtypes = [ctypes.c_void_p, _c_u8_p]
        lib.pgm2_bridge_render_bgra_448x224.restype = ctypes.c_int

        lib.pgm2_pool_create.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int, ctypes.c_int]
        lib.pgm2_pool_create.restype = ctypes.c_void_p
        lib.pgm2_pool_destroy.argtypes = [ctypes.c_void_p]
        lib.pgm2_pool_destroy.restype = None
        lib.pgm2_pool_set_vision.argtypes = [ctypes.c_void_p, ctypes.c_int]
        lib.pgm2_pool_set_vision.restype = ctypes.c_int

        lib.pgm2_pool_load_batch.argtypes = [ctypes.c_void_p, _c_char_p_p, _c_int_p, _c_u8_p]
        lib.pgm2_pool_load_batch.restype = ctypes.c_int
        lib.pgm2_pool_load_batch_vis.argtypes = [
            ctypes.c_void_p, _c_char_p_p, _c_int_p, _c_u8_p, _c_u8_p
        ]
        lib.pgm2_pool_load_batch_vis.restype = ctypes.c_int
        lib.pgm2_pool_load_one.argtypes = [
            ctypes.c_void_p, ctypes.c_int, ctypes.c_char_p, ctypes.c_int, _c_u8_p
        ]
        lib.pgm2_pool_load_one.restype = ctypes.c_int
        lib.pgm2_pool_save_one.argtypes = [
            ctypes.c_void_p, ctypes.c_int, ctypes.c_char_p, ctypes.c_int, _c_u8_p
        ]
        lib.pgm2_pool_save_one.restype = ctypes.c_int
        lib.pgm2_pool_step_batch.argtypes = [ctypes.c_void_p, _c_u8_p, ctypes.c_int, _c_u8_p]
        lib.pgm2_pool_step_batch.restype = ctypes.c_int
        lib.pgm2_pool_step_batch_vis.argtypes = [
            ctypes.c_void_p, _c_u8_p, ctypes.c_int, _c_u8_p, _c_u8_p
        ]
        lib.pgm2_pool_step_batch_vis.restype = ctypes.c_int
        lib.pgm2_pool_step_subset_vis.argtypes = [
            ctypes.c_void_p, _c_int_p, _c_u8_p, ctypes.c_int, ctypes.c_int, _c_u8_p, _c_u8_p
        ]
        lib.pgm2_pool_step_subset_vis.restype = ctypes.c_int
        lib.pgm2_pool_step_one.argtypes = [
            ctypes.c_void_p, ctypes.c_int, ctypes.c_uint8, ctypes.c_int, _c_u8_p
        ]
        lib.pgm2_pool_step_one.restype = ctypes.c_int
        lib.pgm2_pool_step_raw_one.argtypes = [
            ctypes.c_void_p, ctypes.c_int, ctypes.c_uint8, ctypes.c_int, ctypes.c_int, _c_u8_p
        ]
        lib.pgm2_pool_step_raw_one.restype = ctypes.c_int
        lib.pgm2_pool_set_hp_mp_one.argtypes = [
            ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_int, _c_u8_p
        ]
        lib.pgm2_pool_set_hp_mp_one.restype = ctypes.c_int
        lib.pgm2_pool_render_vision_one.argtypes = [ctypes.c_void_p, ctypes.c_int, _c_u8_p]
        lib.pgm2_pool_render_vision_one.restype = ctypes.c_int
        lib.pgm2_pool_render_bgra_one.argtypes = [ctypes.c_void_p, ctypes.c_int, _c_u8_p]
        lib.pgm2_pool_render_bgra_one.restype = ctypes.c_int

        pkt_bytes = int(lib.pgm2_obs_packet_bytes())
        if pkt_bytes != OBS_PACKET_BYTES:
            raise RuntimeError(
                f"libpgm2 obs packet mismatch: got {pkt_bytes}, expected {OBS_PACKET_BYTES}"
            )
        if int(lib.pgm2_vision_rgb_bytes()) != VISION_RGB_BYTES:
            raise RuntimeError("libpgm2 vision rgb byte size mismatch")
        if int(lib.pgm2_fb_bgra_bytes()) != FB_BYTES:
            raise RuntimeError("libpgm2 fb bgra byte size mismatch")
        _LIB_CACHE[key] = lib
        return lib


def _last_error(lib: ctypes.CDLL) -> str:
    msg = lib.pgm2_last_error()
    return msg.decode("utf-8", errors="replace") if msg else "unknown libpgm2 error"


def _get_cached_rom_handle(lib: ctypes.CDLL, rom_zip: Path) -> ctypes.c_void_p:
    key = str(rom_zip)
    with _ROM_LOCK:
        handle = _ROM_CACHE.get(key)
        if handle is not None:
            return handle
        handle = lib.pgm2_rom_load(os.fsencode(key))
        if not handle:
            raise RuntimeError(f"pgm2_rom_load failed for {key}: {_last_error(lib)}")
        _ROM_CACHE[key] = handle
        return handle


class LibPgm2Bridge:
    """Single-environment in-process bridge (pure-RAM or on-demand 2D vision)."""

    def __init__(
        self,
        *,
        worker_id: int = 0,
        rom_name: str = "orleg2_104cn",
        rom_dir: Optional[str | Path] = None,
        rom_zip: Optional[str | Path] = None,
        state_dir: Optional[str | Path] = None,
        shared_state_dir: Optional[str | Path] = None,
        send_pixels: bool = False,
        lib_path: Optional[str | Path] = None,
        persist_saves: bool = True,
    ) -> None:
        self.worker_id = worker_id
        self.rom_name = rom_name
        self.shared_state_dir = _resolve_state_dir(
            state_dir=state_dir, shared_state_dir=shared_state_dir
        )
        self.rom_zip = _resolve_rom_zip(rom_dir=rom_dir, rom_zip=rom_zip)
        self.lib_path = _resolve_lib_path(lib_path=lib_path)
        self.send_pixels = bool(send_pixels)
        self.persist_saves = bool(persist_saves)

        self._lib = _load_capi(self.lib_path)
        self._handle: Optional[ctypes.c_void_p] = None
        self._obs_buf = (ctypes.c_uint8 * OBS_PACKET_BYTES)()
        self._vis_arr = np.empty((3, 56, 112), dtype=np.uint8)
        self._bgra_arr = np.empty((SCREEN_H, SCREEN_W, 4), dtype=np.uint8)

    def __enter__(self) -> LibPgm2Bridge:
        return self

    def __exit__(self, *_: object) -> None:
        self.close()

    def _ensure_handle(self) -> ctypes.c_void_p:
        if self._handle is None:
            rom_h = _get_cached_rom_handle(self._lib, self.rom_zip)
            h = self._lib.pgm2_bridge_create(rom_h, os.fsencode(str(self.shared_state_dir)))
            if not h:
                raise RuntimeError(f"pgm2_bridge_create failed: {_last_error(self._lib)}")
            if self.send_pixels:
                rc = self._lib.pgm2_bridge_set_vision(h, 1)
                if rc != 0:
                    self._lib.pgm2_bridge_destroy(h)
                    raise RuntimeError(f"pgm2_bridge_set_vision failed: {_last_error(self._lib)}")
            self._handle = h
        return self._handle

    def _unpack_buf(self) -> RawObs:
        return unpack_obs(memoryview(self._obs_buf))

    def start(self) -> RawObs:
        h = self._ensure_handle()
        rc = self._lib.pgm2_bridge_pack_obs(h, self._obs_buf)
        if rc != 0:
            raise RuntimeError(f"pgm2_bridge_pack_obs failed: {_last_error(self._lib)}")
        return self._unpack_buf()

    def load_state(self, slot_name: str, warmup_frames: int = 0) -> RawObs:
        h = self._ensure_handle()
        rc = self._lib.pgm2_bridge_load_state(
            h, slot_name.encode("ascii"), int(warmup_frames), self._obs_buf
        )
        if rc != 0:
            raise RuntimeError(f"load_state({slot_name!r}) failed: {_last_error(self._lib)}")
        return self._unpack_buf()

    def save_state(self, slot_name: str) -> RawObs:
        h = self._ensure_handle()
        rc = self._lib.pgm2_bridge_save_state(
            h, slot_name.encode("ascii"), 1 if self.persist_saves else 0, self._obs_buf
        )
        if rc != 0:
            raise RuntimeError(f"save_state({slot_name!r}) failed: {_last_error(self._lib)}")
        return self._unpack_buf()

    def evict_slot(self, slot_name: str) -> None:
        if self._handle is None:
            return
        rc = self._lib.pgm2_bridge_evict_slot(self._handle, slot_name.encode("ascii"))
        if rc != 0:
            raise RuntimeError(f"evict_slot({slot_name!r}) failed: {_last_error(self._lib)}")

    def step(self, action_id: int, repeat_frames: int = 4) -> RawObs:
        h = self._ensure_handle()
        rc = self._lib.pgm2_bridge_step(
            h, int(action_id) & 0xFF, max(1, int(repeat_frames)), self._obs_buf
        )
        if rc != 0:
            raise RuntimeError(f"step({action_id}) failed: {_last_error(self._lib)}")
        return self._unpack_buf()

    def step_raw(
        self,
        bitmask: int,
        repeat_frames: int = 2,
        *,
        cancel_macro: bool = True,
    ) -> RawObs:
        h = self._ensure_handle()
        rc = self._lib.pgm2_bridge_step_raw(
            h,
            int(bitmask) & 0xFF,
            max(1, int(repeat_frames)),
            1 if cancel_macro else 0,
            self._obs_buf,
        )
        if rc != 0:
            raise RuntimeError(f"step_raw({bitmask}) failed: {_last_error(self._lib)}")
        return self._unpack_buf()

    def set_hp_mp(self, hp: int = 0, mp_orbs: Optional[int] = None) -> RawObs:
        h = self._ensure_handle()
        p1 = max(0, int(hp))
        p2 = (int(mp_orbs) + 1) if mp_orbs is not None else 0
        rc = self._lib.pgm2_bridge_set_hp_mp(h, p1, p2, self._obs_buf)
        if rc != 0:
            raise RuntimeError(f"set_hp_mp failed: {_last_error(self._lib)}")
        return self._unpack_buf()

    def set_send_pixels(self, enabled: bool) -> RawObs:
        self.send_pixels = bool(enabled)
        h = self._ensure_handle()
        rc = self._lib.pgm2_bridge_set_vision(h, 1 if self.send_pixels else 0)
        if rc != 0:
            raise RuntimeError(f"pgm2_bridge_set_vision failed: {_last_error(self._lib)}")
        return self.start()

    def get_rgb_frame(self) -> np.ndarray:
        """Returns (224, 448, 3) uint8 RGB rendered on-demand from current state & VBlank sprite latch."""
        h = self._ensure_handle()
        rc = self._lib.pgm2_bridge_render_bgra_448x224(
            h, self._bgra_arr.ctypes.data_as(_c_u8_p)
        )
        if rc != 0:
            raise RuntimeError(f"render_bgra_448x224 failed: {_last_error(self._lib)}")
        return self._bgra_arr[:, :, [2, 1, 0]].copy()

    def get_vision_rgb_56x112(self) -> np.ndarray:
        """Returns bit-exact 4x4 mixed max-avg pooled (3, 56, 112) uint8 RGB."""
        h = self._ensure_handle()
        rc = self._lib.pgm2_bridge_render_vision_56x112(
            h, self._vis_arr.ctypes.data_as(_c_u8_p)
        )
        if rc != 0:
            raise RuntimeError(f"render_vision_56x112 failed: {_last_error(self._lib)}")
        return self._vis_arr.copy()

    def close(self) -> None:
        if self._handle is not None:
            self._lib.pgm2_bridge_destroy(self._handle)
            self._handle = None

    def __del__(self) -> None:
        self.close()


class LibPgm2VecPool:
    """Multi-threaded C++ pool running N Orleg2Bridge instances in parallel with GIL released."""

    def __init__(
        self,
        num_envs: int,
        *,
        num_threads: Optional[int] = None,
        rom_name: str = "orleg2_104cn",
        rom_dir: Optional[str | Path] = None,
        rom_zip: Optional[str | Path] = None,
        state_dir: Optional[str | Path] = None,
        shared_state_dir: Optional[str | Path] = None,
        lib_path: Optional[str | Path] = None,
        persist_saves: bool = True,
        use_vision: bool = False,
    ) -> None:
        self.num_envs = int(num_envs)
        if self.num_envs <= 0:
            raise ValueError("num_envs must be > 0")
        self.num_threads = int(num_threads) if num_threads is not None else self.num_envs
        self.rom_name = rom_name
        self.shared_state_dir = _resolve_state_dir(
            state_dir=state_dir, shared_state_dir=shared_state_dir
        )
        self.rom_zip = _resolve_rom_zip(rom_dir=rom_dir, rom_zip=rom_zip)
        self.lib_path = _resolve_lib_path(lib_path=lib_path)
        self.persist_saves = bool(persist_saves)
        self.use_vision = bool(use_vision)

        self._lib = _load_capi(self.lib_path)
        rom_h = _get_cached_rom_handle(self._lib, self.rom_zip)
        h = self._lib.pgm2_pool_create(
            rom_h,
            os.fsencode(str(self.shared_state_dir)),
            self.num_envs,
            self.num_threads,
        )
        if not h:
            raise RuntimeError(f"pgm2_pool_create failed: {_last_error(self._lib)}")
        if self.use_vision:
            rc = self._lib.pgm2_pool_set_vision(h, 1)
            if rc != 0:
                self._lib.pgm2_pool_destroy(h)
                raise RuntimeError(f"pgm2_pool_set_vision failed: {_last_error(self._lib)}")
        self._handle: Optional[ctypes.c_void_p] = h

        self._batch_obs_buf = (ctypes.c_uint8 * (self.num_envs * OBS_PACKET_BYTES))()
        self._batch_act_buf = (ctypes.c_uint8 * self.num_envs)()
        self._batch_idx_buf = (ctypes.c_int * self.num_envs)()
        self._one_obs_buf = (ctypes.c_uint8 * OBS_PACKET_BYTES)()
        self._batch_vis_arr = np.empty((self.num_envs, 3, 56, 112), dtype=np.uint8)
        self._one_vis_arr = np.empty((3, 56, 112), dtype=np.uint8)
        self._one_bgra_arr = np.empty((SCREEN_H, SCREEN_W, 4), dtype=np.uint8)

    def __enter__(self) -> LibPgm2VecPool:
        return self

    def __exit__(self, *_: object) -> None:
        self.close()

    def _unpack_batch(self, count: Optional[int] = None) -> list[RawObs]:
        n = self.num_envs if count is None else count
        mv = memoryview(self._batch_obs_buf)
        return [
            unpack_obs(mv[i * OBS_PACKET_BYTES : (i + 1) * OBS_PACKET_BYTES])
            for i in range(n)
        ]

    def load_batch(self, slots: Sequence[str], warmups: Sequence[int]) -> list[RawObs]:
        assert self._handle is not None
        if len(slots) != self.num_envs or len(warmups) != self.num_envs:
            raise ValueError("slots and warmups must match num_envs")
        c_slots = (ctypes.c_char_p * self.num_envs)(*(s.encode("ascii") for s in slots))
        c_warmups = (ctypes.c_int * self.num_envs)(*(int(w) for w in warmups))
        rc = self._lib.pgm2_pool_load_batch(
            self._handle, c_slots, c_warmups, self._batch_obs_buf
        )
        if rc != 0:
            raise RuntimeError(f"pgm2_pool_load_batch failed: {_last_error(self._lib)}")
        return self._unpack_batch()

    def load_batch_vis(
        self, slots: Sequence[str], warmups: Sequence[int]
    ) -> tuple[list[RawObs], np.ndarray]:
        assert self._handle is not None
        if len(slots) != self.num_envs or len(warmups) != self.num_envs:
            raise ValueError("slots and warmups must match num_envs")
        c_slots = (ctypes.c_char_p * self.num_envs)(*(s.encode("ascii") for s in slots))
        c_warmups = (ctypes.c_int * self.num_envs)(*(int(w) for w in warmups))
        vis_ptr = self._batch_vis_arr.ctypes.data_as(_c_u8_p) if self.use_vision else _c_u8_p()
        rc = self._lib.pgm2_pool_load_batch_vis(
            self._handle, c_slots, c_warmups, self._batch_obs_buf, vis_ptr
        )
        if rc != 0:
            raise RuntimeError(f"pgm2_pool_load_batch_vis failed: {_last_error(self._lib)}")
        return self._unpack_batch(), self._batch_vis_arr

    def load_one(self, env_idx: int, slot_name: str, warmup_frames: int = 0) -> RawObs:
        assert self._handle is not None
        rc = self._lib.pgm2_pool_load_one(
            self._handle, int(env_idx), slot_name.encode("ascii"), int(warmup_frames), self._one_obs_buf
        )
        if rc != 0:
            raise RuntimeError(f"pgm2_pool_load_one failed: {_last_error(self._lib)}")
        return unpack_obs(memoryview(self._one_obs_buf))

    def save_one(self, env_idx: int, slot_name: str, persist_to_disk: Optional[bool] = None) -> RawObs:
        assert self._handle is not None
        persist = self.persist_saves if persist_to_disk is None else bool(persist_to_disk)
        rc = self._lib.pgm2_pool_save_one(
            self._handle, int(env_idx), slot_name.encode("ascii"), 1 if persist else 0, self._one_obs_buf
        )
        if rc != 0:
            raise RuntimeError(f"pgm2_pool_save_one failed: {_last_error(self._lib)}")
        return unpack_obs(memoryview(self._one_obs_buf))

    def step_batch(self, actions: Sequence[int], repeat_frames: int = 4) -> list[RawObs]:
        assert self._handle is not None
        if len(actions) != self.num_envs:
            raise ValueError("actions length must match num_envs")
        for i in range(self.num_envs):
            self._batch_act_buf[i] = int(actions[i]) & 0xFF
        rc = self._lib.pgm2_pool_step_batch(
            self._handle, self._batch_act_buf, max(1, int(repeat_frames)), self._batch_obs_buf
        )
        if rc != 0:
            raise RuntimeError(f"pgm2_pool_step_batch failed: {_last_error(self._lib)}")
        return self._unpack_batch()

    def step_batch_vis(
        self, actions: Sequence[int], repeat_frames: int = 4
    ) -> tuple[list[RawObs], np.ndarray]:
        assert self._handle is not None
        if len(actions) != self.num_envs:
            raise ValueError("actions length must match num_envs")
        for i in range(self.num_envs):
            self._batch_act_buf[i] = int(actions[i]) & 0xFF
        vis_ptr = self._batch_vis_arr.ctypes.data_as(_c_u8_p) if self.use_vision else _c_u8_p()
        rc = self._lib.pgm2_pool_step_batch_vis(
            self._handle, self._batch_act_buf, max(1, int(repeat_frames)), self._batch_obs_buf, vis_ptr
        )
        if rc != 0:
            raise RuntimeError(f"pgm2_pool_step_batch_vis failed: {_last_error(self._lib)}")
        return self._unpack_batch(), self._batch_vis_arr

    def step_subset_vis(
        self, env_indices: Sequence[int], actions: Sequence[int], repeat_frames: int = 4
    ) -> tuple[list[RawObs], np.ndarray]:
        assert self._handle is not None
        cnt = len(env_indices)
        if cnt != len(actions):
            raise ValueError("env_indices and actions lengths must match")
        if cnt == 0:
            return [], self._batch_vis_arr[:0]
        for k in range(cnt):
            self._batch_idx_buf[k] = int(env_indices[k])
            self._batch_act_buf[k] = int(actions[k]) & 0xFF
        vis_ptr = self._batch_vis_arr.ctypes.data_as(_c_u8_p) if self.use_vision else _c_u8_p()
        rc = self._lib.pgm2_pool_step_subset_vis(
            self._handle,
            self._batch_idx_buf,
            self._batch_act_buf,
            cnt,
            max(1, int(repeat_frames)),
            self._batch_obs_buf,
            vis_ptr,
        )
        if rc != 0:
            raise RuntimeError(f"pgm2_pool_step_subset_vis failed: {_last_error(self._lib)}")
        return self._unpack_batch(cnt), self._batch_vis_arr[:cnt]

    def render_vision_one(self, env_idx: int) -> np.ndarray:
        assert self._handle is not None
        rc = self._lib.pgm2_pool_render_vision_one(
            self._handle, int(env_idx), self._one_vis_arr.ctypes.data_as(_c_u8_p)
        )
        if rc != 0:
            raise RuntimeError(f"pgm2_pool_render_vision_one failed: {_last_error(self._lib)}")
        return self._one_vis_arr.copy()

    def render_bgra_one(self, env_idx: int) -> np.ndarray:
        assert self._handle is not None
        rc = self._lib.pgm2_pool_render_bgra_one(
            self._handle, int(env_idx), self._one_bgra_arr.ctypes.data_as(_c_u8_p)
        )
        if rc != 0:
            raise RuntimeError(f"pgm2_pool_render_bgra_one failed: {_last_error(self._lib)}")
        return self._one_bgra_arr.copy()

    def step_one(self, env_idx: int, action_id: int, repeat_frames: int = 4) -> RawObs:
        assert self._handle is not None
        rc = self._lib.pgm2_pool_step_one(
            self._handle, int(env_idx), int(action_id) & 0xFF, max(1, int(repeat_frames)), self._one_obs_buf
        )
        if rc != 0:
            raise RuntimeError(f"pgm2_pool_step_one failed: {_last_error(self._lib)}")
        return unpack_obs(memoryview(self._one_obs_buf))

    def step_raw_one(
        self, env_idx: int, bitmask: int, repeat_frames: int = 2, *, cancel_macro: bool = True
    ) -> RawObs:
        assert self._handle is not None
        rc = self._lib.pgm2_pool_step_raw_one(
            self._handle,
            int(env_idx),
            int(bitmask) & 0xFF,
            max(1, int(repeat_frames)),
            1 if cancel_macro else 0,
            self._one_obs_buf,
        )
        if rc != 0:
            raise RuntimeError(f"pgm2_pool_step_raw_one failed: {_last_error(self._lib)}")
        return unpack_obs(memoryview(self._one_obs_buf))

    def set_hp_mp_one(self, env_idx: int, hp: int = 0, mp_orbs: Optional[int] = None) -> RawObs:
        assert self._handle is not None
        p1 = max(0, int(hp))
        p2 = (int(mp_orbs) + 1) if mp_orbs is not None else 0
        rc = self._lib.pgm2_pool_set_hp_mp_one(self._handle, int(env_idx), p1, p2, self._one_obs_buf)
        if rc != 0:
            raise RuntimeError(f"pgm2_pool_set_hp_mp_one failed: {_last_error(self._lib)}")
        return unpack_obs(memoryview(self._one_obs_buf))

    def close(self) -> None:
        if self._handle is not None:
            self._lib.pgm2_pool_destroy(self._handle)
            self._handle = None

    def __del__(self) -> None:
        self.close()
