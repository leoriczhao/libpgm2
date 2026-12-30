// license:BSD-3-Clause
// copyright-holders:leoric

#include "c_api.hpp"

#include <exception>
#include <memory>
#include <string>
#include <vector>

#include "orleg2_bridge.hpp"
#include "pgm2_vec_pool.hpp"
#include "pgm2_video.hpp"
#include "rom_loader.hpp"

struct Pgm2RomHandle {
    std::shared_ptr<pgm2::RomSet> roms;
};

struct Pgm2BridgeHandle {
    std::shared_ptr<pgm2::SnapshotCache> cache;
    std::unique_ptr<pgm2::Orleg2Bridge> bridge;
};

struct Pgm2PoolHandle {
    std::unique_ptr<pgm2::Pgm2VecPool> pool;
};

namespace {

thread_local std::string g_last_error;

int set_error(const std::string& msg) {
    g_last_error = msg;
    return -1;
}

template <typename Fn>
int guarded_call(Fn&& fn) {
    try {
        fn();
        return 0;
    } catch (const std::exception& e) {
        return set_error(e.what());
    } catch (...) {
        return set_error("unknown C++ exception");
    }
}

}  // namespace

extern "C" {

int pgm2_obs_packet_bytes(void) {
    return static_cast<int>(pgm2::kObsPacketBytes);
}

int pgm2_vision_rgb_bytes(void) {
    return static_cast<int>(pgm2::kVisionRgbBytes);
}

int pgm2_fb_bgra_bytes(void) {
    return static_cast<int>(pgm2::kFbBytes);
}

const char* pgm2_last_error(void) {
    return g_last_error.c_str();
}

Pgm2RomHandle* pgm2_rom_load(const char* zip_path) {
    try {
        if (!zip_path) {
            set_error("zip_path is null");
            return nullptr;
        }
        auto h = std::make_unique<Pgm2RomHandle>();
        h->roms = std::make_shared<pgm2::RomSet>(pgm2::load_orleg2_104cn_from_zip(zip_path));
        return h.release();
    } catch (const std::exception& e) {
        set_error(e.what());
        return nullptr;
    } catch (...) {
        set_error("unknown C++ exception");
        return nullptr;
    }
}

void pgm2_rom_free(Pgm2RomHandle* rom) {
    delete rom;
}

Pgm2BridgeHandle* pgm2_bridge_create(Pgm2RomHandle* rom, const char* state_dir) {
    try {
        if (!rom || !rom->roms || !state_dir) {
            set_error("invalid argument to pgm2_bridge_create");
            return nullptr;
        }
        auto h = std::make_unique<Pgm2BridgeHandle>();
        h->cache = std::make_shared<pgm2::SnapshotCache>(rom->roms, std::string(state_dir));
        h->bridge = std::make_unique<pgm2::Orleg2Bridge>(rom->roms, h->cache);
        return h.release();
    } catch (const std::exception& e) {
        set_error(e.what());
        return nullptr;
    } catch (...) {
        set_error("unknown C++ exception");
        return nullptr;
    }
}

void pgm2_bridge_destroy(Pgm2BridgeHandle* bridge) {
    delete bridge;
}

int pgm2_bridge_load_state(Pgm2BridgeHandle* bridge, const char* slot, int warmup_frames, uint8_t* out_obs) {
    return guarded_call([&]() {
        if (!bridge || !bridge->bridge || !slot || !out_obs) {
            throw std::invalid_argument("invalid argument to pgm2_bridge_load_state");
        }
        bridge->bridge->load_state(slot, warmup_frames, out_obs);
    });
}

int pgm2_bridge_save_state(Pgm2BridgeHandle* bridge, const char* slot, int persist_to_disk, uint8_t* out_obs) {
    return guarded_call([&]() {
        if (!bridge || !bridge->bridge || !slot || !out_obs) {
            throw std::invalid_argument("invalid argument to pgm2_bridge_save_state");
        }
        bridge->bridge->save_state(slot, persist_to_disk != 0, out_obs);
    });
}

int pgm2_bridge_evict_slot(Pgm2BridgeHandle* bridge, const char* slot) {
    return guarded_call([&]() {
        if (!bridge || !bridge->bridge || !slot) {
            throw std::invalid_argument("invalid argument to pgm2_bridge_evict_slot");
        }
        bridge->bridge->evict_slot(slot);
    });
}

int pgm2_bridge_step(Pgm2BridgeHandle* bridge, uint8_t action_id, int repeat_frames, uint8_t* out_obs) {
    return guarded_call([&]() {
        if (!bridge || !bridge->bridge || !out_obs) {
            throw std::invalid_argument("invalid argument to pgm2_bridge_step");
        }
        bridge->bridge->step(action_id, repeat_frames, out_obs);
    });
}

int pgm2_bridge_step_raw(
    Pgm2BridgeHandle* bridge, uint8_t bitmask, int repeat_frames, int cancel_macro, uint8_t* out_obs
) {
    return guarded_call([&]() {
        if (!bridge || !bridge->bridge || !out_obs) {
            throw std::invalid_argument("invalid argument to pgm2_bridge_step_raw");
        }
        bridge->bridge->step_raw(bitmask, repeat_frames, cancel_macro != 0, out_obs);
    });
}

int pgm2_bridge_set_hp_mp(Pgm2BridgeHandle* bridge, int hp, int mp_orbs_plus_1, uint8_t* out_obs) {
    return guarded_call([&]() {
        if (!bridge || !bridge->bridge || !out_obs) {
            throw std::invalid_argument("invalid argument to pgm2_bridge_set_hp_mp");
        }
        bridge->bridge->set_hp_mp(hp, mp_orbs_plus_1, out_obs);
    });
}

int pgm2_bridge_pack_obs(Pgm2BridgeHandle* bridge, uint8_t* out_obs) {
    return guarded_call([&]() {
        if (!bridge || !bridge->bridge || !out_obs) {
            throw std::invalid_argument("invalid argument to pgm2_bridge_pack_obs");
        }
        bridge->bridge->pack_obs(out_obs);
    });
}

int pgm2_bridge_set_vision(Pgm2BridgeHandle* bridge, int enabled) {
    return guarded_call([&]() {
        if (!bridge || !bridge->bridge) {
            throw std::invalid_argument("invalid argument to pgm2_bridge_set_vision");
        }
        bridge->bridge->set_vision_enabled(enabled != 0);
    });
}

int pgm2_bridge_render_vision_56x112(Pgm2BridgeHandle* bridge, uint8_t* out_rgb_chw) {
    return guarded_call([&]() {
        if (!bridge || !bridge->bridge || !out_rgb_chw) {
            throw std::invalid_argument("invalid argument to pgm2_bridge_render_vision_56x112");
        }
        bridge->bridge->render_vision_56x112(out_rgb_chw);
    });
}

int pgm2_bridge_render_bgra_448x224(Pgm2BridgeHandle* bridge, uint8_t* out_bgra) {
    return guarded_call([&]() {
        if (!bridge || !bridge->bridge || !out_bgra) {
            throw std::invalid_argument("invalid argument to pgm2_bridge_render_bgra_448x224");
        }
        bridge->bridge->render_bgra_448x224(out_bgra);
    });
}

Pgm2PoolHandle* pgm2_pool_create(Pgm2RomHandle* rom, const char* state_dir, int num_envs, int num_threads) {
    try {
        if (!rom || !rom->roms || !state_dir) {
            set_error("invalid argument to pgm2_pool_create");
            return nullptr;
        }
        auto h = std::make_unique<Pgm2PoolHandle>();
        h->pool = std::make_unique<pgm2::Pgm2VecPool>(rom->roms, std::string(state_dir), num_envs, num_threads);
        return h.release();
    } catch (const std::exception& e) {
        set_error(e.what());
        return nullptr;
    } catch (...) {
        set_error("unknown C++ exception");
        return nullptr;
    }
}

void pgm2_pool_destroy(Pgm2PoolHandle* pool) {
    delete pool;
}

int pgm2_pool_set_vision(Pgm2PoolHandle* pool, int enabled) {
    return guarded_call([&]() {
        if (!pool || !pool->pool) {
            throw std::invalid_argument("invalid argument to pgm2_pool_set_vision");
        }
        pool->pool->set_vision_enabled(enabled != 0);
    });
}

int pgm2_pool_load_batch_vis(
    Pgm2PoolHandle* pool, const char* const* slots, const int* warmups, uint8_t* out_obs_buf, uint8_t* out_vis_buf
) {
    return guarded_call([&]() {
        if (!pool || !pool->pool || !slots || !warmups || !out_obs_buf) {
            throw std::invalid_argument("invalid argument to pgm2_pool_load_batch_vis");
        }
        const int n = pool->pool->num_envs();
        std::vector<std::string> slot_vec;
        std::vector<int> warmup_vec;
        slot_vec.reserve(static_cast<std::size_t>(n));
        warmup_vec.reserve(static_cast<std::size_t>(n));
        for (int i = 0; i < n; ++i) {
            if (!slots[i]) {
                throw std::invalid_argument("null slot string in pgm2_pool_load_batch_vis");
            }
            slot_vec.emplace_back(slots[i]);
            warmup_vec.push_back(warmups[i]);
        }
        pool->pool->load_batch(slot_vec, warmup_vec, out_obs_buf, out_vis_buf);
    });
}

int pgm2_pool_load_batch(
    Pgm2PoolHandle* pool, const char* const* slots, const int* warmups, uint8_t* out_obs_buf
) {
    return pgm2_pool_load_batch_vis(pool, slots, warmups, out_obs_buf, nullptr);
}

int pgm2_pool_load_one(
    Pgm2PoolHandle* pool, int env_idx, const char* slot, int warmup_frames, uint8_t* out_obs
) {
    return guarded_call([&]() {
        if (!pool || !pool->pool || !slot || !out_obs) {
            throw std::invalid_argument("invalid argument to pgm2_pool_load_one");
        }
        pool->pool->load_one(env_idx, slot, warmup_frames, out_obs);
    });
}

int pgm2_pool_save_one(
    Pgm2PoolHandle* pool, int env_idx, const char* slot, int persist_to_disk, uint8_t* out_obs
) {
    return guarded_call([&]() {
        if (!pool || !pool->pool || !slot || !out_obs) {
            throw std::invalid_argument("invalid argument to pgm2_pool_save_one");
        }
        pool->pool->save_one(env_idx, slot, persist_to_disk != 0, out_obs);
    });
}

int pgm2_pool_step_batch_vis(
    Pgm2PoolHandle* pool, const uint8_t* actions, int repeat_frames, uint8_t* out_obs_buf, uint8_t* out_vis_buf
) {
    return guarded_call([&]() {
        if (!pool || !pool->pool || !actions || !out_obs_buf) {
            throw std::invalid_argument("invalid argument to pgm2_pool_step_batch_vis");
        }
        pool->pool->step_batch(actions, repeat_frames, out_obs_buf, out_vis_buf);
    });
}

int pgm2_pool_step_batch(
    Pgm2PoolHandle* pool, const uint8_t* actions, int repeat_frames, uint8_t* out_obs_buf
) {
    return pgm2_pool_step_batch_vis(pool, actions, repeat_frames, out_obs_buf, nullptr);
}

int pgm2_pool_step_subset_vis(
    Pgm2PoolHandle* pool,
    const int* env_indices,
    const uint8_t* actions,
    int count,
    int repeat_frames,
    uint8_t* out_obs_buf,
    uint8_t* out_vis_buf
) {
    return guarded_call([&]() {
        if (!pool || !pool->pool || count < 0 || (count > 0 && (!env_indices || !actions || !out_obs_buf))) {
            throw std::invalid_argument("invalid argument to pgm2_pool_step_subset_vis");
        }
        pool->pool->step_subset(env_indices, actions, count, repeat_frames, out_obs_buf, out_vis_buf);
    });
}

int pgm2_pool_step_one(
    Pgm2PoolHandle* pool, int env_idx, uint8_t action_id, int repeat_frames, uint8_t* out_obs
) {
    return guarded_call([&]() {
        if (!pool || !pool->pool || !out_obs) {
            throw std::invalid_argument("invalid argument to pgm2_pool_step_one");
        }
        pool->pool->step_one(env_idx, action_id, repeat_frames, out_obs);
    });
}

int pgm2_pool_step_raw_one(
    Pgm2PoolHandle* pool, int env_idx, uint8_t bitmask, int repeat_frames, int cancel_macro, uint8_t* out_obs
) {
    return guarded_call([&]() {
        if (!pool || !pool->pool || !out_obs) {
            throw std::invalid_argument("invalid argument to pgm2_pool_step_raw_one");
        }
        pool->pool->step_raw_one(env_idx, bitmask, repeat_frames, cancel_macro != 0, out_obs);
    });
}

int pgm2_pool_set_hp_mp_one(
    Pgm2PoolHandle* pool, int env_idx, int hp, int mp_orbs_plus_1, uint8_t* out_obs
) {
    return guarded_call([&]() {
        if (!pool || !pool->pool || !out_obs) {
            throw std::invalid_argument("invalid argument to pgm2_pool_set_hp_mp_one");
        }
        pool->pool->set_hp_mp_one(env_idx, hp, mp_orbs_plus_1, out_obs);
    });
}

int pgm2_pool_render_vision_one(Pgm2PoolHandle* pool, int env_idx, uint8_t* out_rgb_chw) {
    return guarded_call([&]() {
        if (!pool || !pool->pool || !out_rgb_chw) {
            throw std::invalid_argument("invalid argument to pgm2_pool_render_vision_one");
        }
        pool->pool->render_vision_one(env_idx, out_rgb_chw);
    });
}

int pgm2_pool_render_bgra_one(Pgm2PoolHandle* pool, int env_idx, uint8_t* out_bgra) {
    return guarded_call([&]() {
        if (!pool || !pool->pool || !out_bgra) {
            throw std::invalid_argument("invalid argument to pgm2_pool_render_bgra_one");
        }
        pool->pool->render_bgra_one(env_idx, out_bgra);
    });
}

}  // extern "C"
