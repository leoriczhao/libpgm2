// license:BSD-3-Clause
// copyright-holders:leoric
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "pgm2_machine.hpp"
#include "pgm2_video.hpp"
#include "rom_loader.hpp"

namespace pgm2 {

constexpr std::size_t kObsPacketBytes = 568;

// Thread-safe snapshot cache shared across all workers in a process / pool.
class SnapshotCache {
public:
    SnapshotCache(std::shared_ptr<RomSet> roms, std::string state_dir);

    std::shared_ptr<const Pgm2MachineState> get_or_load(const std::string& slot);
    void put(const std::string& slot, const Pgm2MachineState& state, bool persist_to_disk);
    void evict(const std::string& slot);

    const std::string& state_dir() const { return state_dir_; }

private:
    std::string find_file(const std::string& slot, const std::string& ext) const;
    std::string save_path(const std::string& slot) const;

    std::shared_ptr<RomSet> roms_;
    std::string state_dir_;
    std::mutex mutex_;
    std::unordered_map<std::string, std::shared_ptr<const Pgm2MachineState>> cache_;
};

// Native C++ RL bridge, macro runner, and RAM observation packer for orleg2_104cn.
class Orleg2Bridge {
public:
    Orleg2Bridge(
        std::shared_ptr<RomSet> roms,
        std::shared_ptr<SnapshotCache> cache,
        bool create_own_runtime = true
    );

    void load_state(
        const std::string& slot,
        int warmup_frames,
        uint8_t out_obs[kObsPacketBytes],
        Pgm2JitRuntime* runtime = nullptr
    );
    void save_state(const std::string& slot, bool persist_to_disk, uint8_t out_obs[kObsPacketBytes]);
    void evict_slot(const std::string& slot);
    void step(
        uint8_t action_id,
        int repeat_frames,
        uint8_t out_obs[kObsPacketBytes],
        Pgm2JitRuntime* runtime = nullptr
    );
    void step_raw(
        uint8_t bitmask,
        int repeat_frames,
        bool cancel_macro,
        uint8_t out_obs[kObsPacketBytes],
        Pgm2JitRuntime* runtime = nullptr
    );
    void set_hp_mp(int hp, int mp_orbs_plus_1, uint8_t out_obs[kObsPacketBytes]);
    void pack_obs(uint8_t out_obs[kObsPacketBytes]) const;

    void set_vision_enabled(bool enabled);
    bool vision_enabled() const { return vision_enabled_; }
    void render_vision_56x112(uint8_t out_rgb_chw[kVisionRgbBytes]);
    void render_bgra_448x224(uint8_t out_bgra[kFbBytes]);

    const Pgm2Machine& machine() const { return machine_; }
    Pgm2Machine& machine() { return machine_; }
    uint32_t emu_frame() const { return emu_frame_; }

private:
    enum class WaitKind : uint8_t {
        None = 0,
        AnimEqWukongIdle = 1,
        ZLeMinus35 = 2,
    };

    struct MacroStep {
        int frames = 0;
        int max_frames = 0;
        uint8_t mask = 0;
        WaitKind wait_kind = WaitKind::None;
    };

    struct MacroRunner {
        int id = 0;
        std::vector<MacroStep> steps;
        std::size_t idx = 0;
        int frame = 0;
        bool cancelable = false;
        int facing = 1;
    };

    static void append_236a(std::vector<MacroStep>& list, uint8_t fwd);
    static void append_28a(std::vector<MacroStep>& list);
    static void append_66a(std::vector<MacroStep>& list, uint8_t fwd);
    static void append_aaaa(std::vector<MacroStep>& list, int hits, int gap);
    static void append_clean_aaa(std::vector<MacroStep>& list, int hits, int gap);
    static std::pair<std::vector<MacroStep>, bool> build_macro(
        int act_id, uint16_t cid, int facing, bool airborne, bool special_sealed,
        uint16_t p1_act_state = 0
    );

    void step_one_frame_action(uint8_t act_id, int sub_idx, Pgm2JitRuntime* runtime);
    void step_one_frame_raw(uint8_t bitmask, Pgm2JitRuntime* runtime);
    void apply_and_step_frame(uint8_t next_mask, bool next_start1, Pgm2JitRuntime* runtime);
    uint8_t find_guard_dir(uint8_t fallback_fwd) const;
    void reset_proj_velocity_tracker();
    void update_proj_velocity_tracker();
    void latch_sprite_next();
    void latch_display();

    uint8_t ram_u8(uint32_t off) const;
    uint16_t ram_u16(uint32_t off) const;
    int16_t ram_i16(uint32_t off) const;
    uint32_t ram_u32(uint32_t off) const;
    void ram_write_i16(uint32_t off, int16_t val);
    void ram_write_u16(uint32_t off, uint16_t val);

    std::shared_ptr<RomSet> roms_;
    Pgm2Machine machine_;
    std::shared_ptr<SnapshotCache> cache_;
    std::optional<MacroRunner> runner_;
    uint32_t emu_frame_ = 0;
    uint32_t cutscene_f_ = 0;
    uint8_t seamless_mode_ = 0;
    int seamless_phase_ = 0;
    int seamless_hold_rem_ = 0;
    uint8_t latched_p1_mask_ = 0;
    bool latched_start1_ = false;
    bool vision_enabled_ = false;
    SpriteLatch sprite_latch_next_{};
    DisplayLatch display_latch_{};
    std::unique_ptr<Pgm2VideoRenderer> renderer_;
    mutable std::optional<uint16_t> cached_cid_;
    std::array<int16_t, 32> proj_last_x_{};
    std::array<int8_t, 32> proj_vx_sgn_{};
    std::array<uint8_t, 32> proj_still_f_{};
    std::array<uint8_t, 32> proj_active_{};
};

}  // namespace pgm2
