# license:BSD-3-Clause
# copyright-holders:leoric
"""568-byte binary observation packet layout and P1 hardware bitmask constants."""

from __future__ import annotations

import struct
from dataclasses import dataclass, field
from typing import Union

import numpy as np

# Native PGM2 P1 hardware bitmask constants for step_raw
BTN_NONE = 0
BTN_UP = 1
BTN_DOWN = 2
BTN_LEFT = 4
BTN_RIGHT = 8
BTN_A = 16
BTN_B = 32
BTN_C = 64
BTN_D = 128

HEADER_STRUCT = struct.Struct("<IIiiiiIhhhHHHHHHHIIBBBBHHBBBBI")  # 72 bytes
ENEMY_STRUCT = struct.Struct("<hhhhhHHHHHI")  # 24 bytes
PROJ_STRUCT = struct.Struct("<hhhHHHI")  # 16 bytes
EXT_HEADER_STRUCT = struct.Struct("<hhhhhHHHHH12B")  # 32 bytes
PICKUP_STRUCT = struct.Struct("<hhhBB")  # 8 bytes

ENEMY_SLOTS = 12
ENEMY_RAW_COLS = 11  # ex, ey, ez, hp, max_hp, facing, state, species_id, act_state, boss_phase, anim_ptr
PROJ_SLOTS = 8
PROJ_RAW_COLS = 7  # px, py, pz, pw, ph, pflg, anim_ptr
BAG_SLOTS = 4
PICKUP_SLOTS = 6
PICKUP_RAW_COLS = 5  # x, y, z, kind, extra

OBS_PACKET_BYTES = (
    HEADER_STRUCT.size
    + ENEMY_SLOTS * ENEMY_STRUCT.size
    + PROJ_SLOTS * PROJ_STRUCT.size
    + EXT_HEADER_STRUCT.size
    + PICKUP_SLOTS * PICKUP_STRUCT.size
)  # 568 bytes

SCREEN_W = 448
SCREEN_H = 224
FB_BYTES = SCREEN_W * SCREEN_H * 4  # 401,408 bytes BGRA32


@dataclass
class RawObs:
    emu_frame: int
    stage_tick: int
    world_x: int
    lane_y: int
    height_z: int
    cam_x: int
    anim_ptr: int
    hp: int
    max_hp: int
    screen_x: int
    facing: int
    state: int
    char_id: int
    mp_bar: int
    mp_orbs: int
    lives: int
    bgscroll: int
    macro_flags: int
    enemies: np.ndarray  # shape (12, 11) int64
    projectiles: np.ndarray  # shape (8, 7) int64
    stage_id: int = 0
    substage_id: int = 0
    room_id: int = 0
    illusion_flag: int = 0
    stage_timer: int = 99
    illusion_timer: int = 0
    p1_act_state: int = 0
    item_count: int = 0
    item_id: int = 0
    p1_level: int = 0
    score_div100: int = 0
    gold: int = 0
    illusion_elem: int = 0
    p1_burst_timer: int = 0
    p1_invul: int = 0
    p1_kdwake: int = 0
    p1_act_tmr: int = 0
    room_min_x: int = 0
    room_max_x: int = 512
    walk_min_y: int = 120
    walk_max_y: int = 248
    map_width: int = 1536
    scroll_locked: int = 0
    go_timer: int = 0
    rabbit_timer: int = 0
    rabbit_alive: int = 0
    rabbit_ready: int = 0
    item_menu_open: int = 0
    item_wheel_state: int = 2
    stage_event: int = 0
    bag_slots: np.ndarray = field(default_factory=lambda: np.zeros((BAG_SLOTS, 3), dtype=np.int64))
    pickups: np.ndarray = field(default_factory=lambda: np.zeros((PICKUP_SLOTS, PICKUP_RAW_COLS), dtype=np.int64))


BufferLike = Union[bytes, bytearray, memoryview]


def unpack_obs(buf: BufferLike) -> RawObs:
    if len(buf) != OBS_PACKET_BYTES:
        raise ValueError(f"Expected {OBS_PACKET_BYTES} obs bytes, got {len(buf)}")
    (
        emu_frame,
        stage_tick,
        world_x,
        lane_y,
        height_z,
        cam_x,
        anim_ptr,
        hp,
        max_hp,
        screen_x,
        gold,
        facing,
        state,
        char_id,
        mp_bar,
        mp_orbs,
        lives,
        bgscroll,
        macro_flags,
        stage_id,
        substage_id,
        illusion_flag,
        stage_timer,
        illusion_timer,
        p1_act_state,
        item_count,
        item_id,
        p1_level,
        room_id,
        score_div100,
    ) = HEADER_STRUCT.unpack_from(buf, 0)

    illu_on = illusion_flag & 1
    illu_elem = (illusion_flag >> 1) & 0x07
    p1_burst_timer = bgscroll & 0xFFFF
    p1_invul = (bgscroll >> 16) & 1
    p1_kdwake = (bgscroll >> 17) & 1
    p1_act_tmr = (bgscroll >> 24) & 0xFF

    enemies = np.zeros((ENEMY_SLOTS, ENEMY_RAW_COLS), dtype=np.int64)
    offset = HEADER_STRUCT.size
    for k in range(ENEMY_SLOTS):
        enemies[k] = ENEMY_STRUCT.unpack_from(buf, offset)
        offset += ENEMY_STRUCT.size

    projectiles = np.zeros((PROJ_SLOTS, PROJ_RAW_COLS), dtype=np.int64)
    for k in range(PROJ_SLOTS):
        projectiles[k] = PROJ_STRUCT.unpack_from(buf, offset)
        offset += PROJ_STRUCT.size

    (
        room_min_x,
        room_max_x,
        walk_min_y,
        walk_max_y,
        map_width,
        scroll_locked,
        go_timer,
        rabbit_timer,
        rabbit_bag_flags,
        stage_event,
        b0_f, b0_i, b0_c,
        b1_f, b1_i, b1_c,
        b2_f, b2_i, b2_c,
        b3_f, b3_i, b3_c,
    ) = EXT_HEADER_STRUCT.unpack_from(buf, offset)
    offset += EXT_HEADER_STRUCT.size

    rabbit_alive = rabbit_bag_flags & 1
    rabbit_ready = (rabbit_bag_flags >> 1) & 1
    item_menu_open = (rabbit_bag_flags >> 8) & 1
    item_wheel_state = (rabbit_bag_flags >> 9) & 0x03
    bag_slots = np.array(
        [
            [b0_f, b0_i, b0_c],
            [b1_f, b1_i, b1_c],
            [b2_f, b2_i, b2_c],
            [b3_f, b3_i, b3_c],
        ],
        dtype=np.int64,
    )

    pickups = np.zeros((PICKUP_SLOTS, PICKUP_RAW_COLS), dtype=np.int64)
    for k in range(PICKUP_SLOTS):
        pickups[k] = PICKUP_STRUCT.unpack_from(buf, offset)
        offset += PICKUP_STRUCT.size

    return RawObs(
        emu_frame=emu_frame,
        stage_tick=stage_tick,
        world_x=world_x,
        lane_y=lane_y,
        height_z=height_z,
        cam_x=cam_x,
        anim_ptr=anim_ptr,
        hp=hp,
        max_hp=max_hp,
        screen_x=screen_x,
        facing=facing,
        state=state,
        char_id=char_id,
        mp_bar=mp_bar,
        mp_orbs=mp_orbs,
        lives=lives,
        bgscroll=bgscroll,
        macro_flags=macro_flags,
        enemies=enemies,
        projectiles=projectiles,
        stage_id=stage_id,
        substage_id=substage_id,
        room_id=room_id,
        illusion_flag=illu_on,
        stage_timer=stage_timer,
        illusion_timer=illusion_timer,
        p1_act_state=p1_act_state,
        item_count=item_count,
        item_id=item_id,
        p1_level=p1_level,
        score_div100=score_div100,
        gold=gold,
        illusion_elem=illu_elem,
        p1_burst_timer=p1_burst_timer,
        p1_invul=p1_invul,
        p1_kdwake=p1_kdwake,
        p1_act_tmr=p1_act_tmr,
        room_min_x=room_min_x,
        room_max_x=room_max_x,
        walk_min_y=walk_min_y,
        walk_max_y=walk_max_y,
        map_width=map_width,
        scroll_locked=scroll_locked,
        go_timer=go_timer,
        rabbit_timer=rabbit_timer,
        rabbit_alive=rabbit_alive,
        rabbit_ready=rabbit_ready,
        item_menu_open=item_menu_open,
        item_wheel_state=item_wheel_state,
        stage_event=stage_event,
        bag_slots=bag_slots,
        pickups=pickups,
    )
