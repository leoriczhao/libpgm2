// license:BSD-3-Clause
// copyright-holders:leoric
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct Pgm2RomHandle Pgm2RomHandle;
typedef struct Pgm2BridgeHandle Pgm2BridgeHandle;
typedef struct Pgm2PoolHandle Pgm2PoolHandle;

int pgm2_obs_packet_bytes(void);
int pgm2_vision_rgb_bytes(void);
int pgm2_fb_bgra_bytes(void);
const char* pgm2_last_error(void);

Pgm2RomHandle* pgm2_rom_load(const char* zip_path);
void pgm2_rom_free(Pgm2RomHandle* rom);

Pgm2BridgeHandle* pgm2_bridge_create(Pgm2RomHandle* rom, const char* state_dir);
void pgm2_bridge_destroy(Pgm2BridgeHandle* bridge);
int pgm2_bridge_load_state(Pgm2BridgeHandle* bridge, const char* slot, int warmup_frames, uint8_t* out_obs);
int pgm2_bridge_save_state(Pgm2BridgeHandle* bridge, const char* slot, int persist_to_disk, uint8_t* out_obs);
int pgm2_bridge_evict_slot(Pgm2BridgeHandle* bridge, const char* slot);
int pgm2_bridge_step(Pgm2BridgeHandle* bridge, uint8_t action_id, int repeat_frames, uint8_t* out_obs);
int pgm2_bridge_step_raw(Pgm2BridgeHandle* bridge, uint8_t bitmask, int repeat_frames, int cancel_macro, uint8_t* out_obs);
int pgm2_bridge_set_hp_mp(Pgm2BridgeHandle* bridge, int hp, int mp_orbs_plus_1, uint8_t* out_obs);
int pgm2_bridge_pack_obs(Pgm2BridgeHandle* bridge, uint8_t* out_obs);
int pgm2_bridge_set_vision(Pgm2BridgeHandle* bridge, int enabled);
int pgm2_bridge_render_vision_56x112(Pgm2BridgeHandle* bridge, uint8_t* out_rgb_chw);
int pgm2_bridge_render_bgra_448x224(Pgm2BridgeHandle* bridge, uint8_t* out_bgra);

Pgm2PoolHandle* pgm2_pool_create(Pgm2RomHandle* rom, const char* state_dir, int num_envs, int num_threads);
void pgm2_pool_destroy(Pgm2PoolHandle* pool);
int pgm2_pool_set_vision(Pgm2PoolHandle* pool, int enabled);
int pgm2_pool_load_batch(Pgm2PoolHandle* pool, const char* const* slots, const int* warmups, uint8_t* out_obs_buf);
int pgm2_pool_load_batch_vis(Pgm2PoolHandle* pool, const char* const* slots, const int* warmups, uint8_t* out_obs_buf, uint8_t* out_vis_buf);
int pgm2_pool_load_one(Pgm2PoolHandle* pool, int env_idx, const char* slot, int warmup_frames, uint8_t* out_obs);
int pgm2_pool_save_one(Pgm2PoolHandle* pool, int env_idx, const char* slot, int persist_to_disk, uint8_t* out_obs);
int pgm2_pool_step_batch(Pgm2PoolHandle* pool, const uint8_t* actions, int repeat_frames, uint8_t* out_obs_buf);
int pgm2_pool_step_batch_vis(Pgm2PoolHandle* pool, const uint8_t* actions, int repeat_frames, uint8_t* out_obs_buf, uint8_t* out_vis_buf);
int pgm2_pool_step_subset_vis(Pgm2PoolHandle* pool, const int* env_indices, const uint8_t* actions, int count, int repeat_frames, uint8_t* out_obs_buf, uint8_t* out_vis_buf);
int pgm2_pool_step_one(Pgm2PoolHandle* pool, int env_idx, uint8_t action_id, int repeat_frames, uint8_t* out_obs);
int pgm2_pool_step_raw_one(Pgm2PoolHandle* pool, int env_idx, uint8_t bitmask, int repeat_frames, int cancel_macro, uint8_t* out_obs);
int pgm2_pool_set_hp_mp_one(Pgm2PoolHandle* pool, int env_idx, int hp, int mp_orbs_plus_1, uint8_t* out_obs);
int pgm2_pool_render_vision_one(Pgm2PoolHandle* pool, int env_idx, uint8_t* out_rgb_chw);
int pgm2_pool_render_bgra_one(Pgm2PoolHandle* pool, int env_idx, uint8_t* out_bgra);

#ifdef __cplusplus
}
#endif
