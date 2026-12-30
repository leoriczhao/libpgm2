// license:BSD-3-Clause
// copyright-holders:leoric
#pragma once

#include <array>
#include <cstdint>
#include <memory>

#include <dynarmic/interface/A32/a32.h>
#include <dynarmic/interface/A32/config.h>

#include "arm_cp15.hpp"
#include "pgm2_bus.hpp"
#include "rom_loader.hpp"

namespace pgm2 {

// Complete standalone PGM2 machine (orleg2_104cn) with Dynarmic A32 v5TE JIT.
// Multiple Pgm2Machine instances safely share one immutable RomSet across threads.
class Pgm2Machine {
public:
    explicit Pgm2Machine(std::shared_ptr<RomSet> roms);
    ~Pgm2Machine();

    Pgm2Machine(const Pgm2Machine&) = delete;
    Pgm2Machine& operator=(const Pgm2Machine&) = delete;

    void reset();
    void step_frame();
    void step_frames(int count);

    void save_snapshot(Pgm2MachineState& out) const;
    void load_snapshot(const Pgm2MachineState& snap);

    void set_p1_input(uint8_t p1_active_high_mask, bool start1 = false, bool coin1 = false) {
        bus_.set_p1_input(p1_active_high_mask, start1, coin1);
    }

    const Pgm2MachineState& state() const { return state_; }
    Pgm2MachineState& state() { return state_; }
    Pgm2Bus& bus() { return bus_; }

    uint32_t pc() const { return jit_->Regs()[15]; }
    uint32_t cpsr() const { return jit_->Cpsr(); }

    uint64_t unexpected_exceptions() const { return unexpected_exceptions_; }
    uint64_t interpreter_fallbacks() const { return interpreter_fallbacks_; }
    uint64_t priv_traps() const { return priv_traps_; }
    uint64_t speedup_skips() const { return speedup_skips_; }
    uint64_t cache_clears() const { return cache_clears_; }
    uint64_t range_invalidates() const { return range_invalidates_; }
    uint64_t executed_cycles_before_skip() const { return executed_cycles_before_skip_; }
    uint64_t jit_runs() const { return jit_runs_; }
    uint64_t cb_r8() const { return cb_reads_; }
    uint64_t cb_w8() const { return cb_writes_; }
    uint32_t last_exception_pc() const { return last_exception_pc_; }
    int last_exception_code() const { return last_exception_code_; }

private:
    class Callbacks;

    static int mode_to_bank(uint32_t mode);
    void sync_state_from_jit();
    void sync_jit_from_state();
    void rebuild_page_table();
    void switch_mode(uint32_t new_mode);
    void deliver_irq_if_pending();
    void raise_swi();
    void handle_priv_insn(uint32_t pc, uint32_t insn);
    void run_until(uint64_t target_cycle);

    std::shared_ptr<RomSet> roms_;
    Pgm2MachineState state_;
    Pgm2Bus bus_;
    std::shared_ptr<Arm946CP15> cp15_;
    std::unique_ptr<Callbacks> cb_;
    std::unique_ptr<Dynarmic::A32::Jit> jit_;

    std::array<bool, kMainRamSize / 4096> mainram_code_pages_{};
    std::unique_ptr<std::array<std::uint8_t*, Dynarmic::A32::UserConfig::NUM_PAGE_TABLE_ENTRIES>> page_table_;
    uint64_t next_event_cycle_ = 0;
    int64_t ticks_remaining_ = 0;
    uint32_t zero_poll_streak_ = 0;
    bool need_cache_clear_ = false;

    uint64_t unexpected_exceptions_ = 0;
    uint64_t interpreter_fallbacks_ = 0;
    uint64_t priv_traps_ = 0;
    uint64_t speedup_skips_ = 0;
    uint64_t cache_clears_ = 0;
    uint64_t range_invalidates_ = 0;
    uint64_t executed_cycles_before_skip_ = 0;
    uint64_t jit_runs_ = 0;
    uint64_t cb_reads_ = 0;
    uint64_t cb_writes_ = 0;
    uint32_t last_exception_pc_ = 0;
    int last_exception_code_ = -1;
};

}  // namespace pgm2
