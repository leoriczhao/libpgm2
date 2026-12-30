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

class Pgm2Machine;

// Per-thread Dynarmic A32 JIT execution runtime shared across multiple Pgm2Machine instances.
// Owns one 16 MB JIT code cache and one 8 MB absolute-offset page table; switching between
// decrypted machines rewrites only the 160 mutable pages (~1.28 KB, zero memcpy, zero recompile).
// Not thread-safe across concurrent callers: dedicate one Pgm2JitRuntime per worker thread.
class Pgm2JitRuntime {
public:
    explicit Pgm2JitRuntime(std::shared_ptr<RomSet> roms);
    ~Pgm2JitRuntime();

    Pgm2JitRuntime(const Pgm2JitRuntime&) = delete;
    Pgm2JitRuntime& operator=(const Pgm2JitRuntime&) = delete;

    void unbind_if(const Pgm2Machine* machine);

private:
    friend class Pgm2Machine;
    class Callbacks;

    void bind(Pgm2Machine& machine);
    void unbind_active();
    void clear_cache_and_remapping(Pgm2Machine& machine);
    void invalidate_code_range(uint32_t addr, uint32_t len);
    void sync_page_table_for(Pgm2Machine& machine);

    std::shared_ptr<RomSet> roms_;
    std::shared_ptr<Arm946CP15> cp15_;
    std::unique_ptr<Callbacks> cb_;
    std::unique_ptr<std::array<std::uint8_t*, Dynarmic::A32::UserConfig::NUM_PAGE_TABLE_ENTRIES>> page_table_;
    std::unique_ptr<Dynarmic::A32::Jit> jit_;

    Pgm2Machine* active_ = nullptr;
    Pgm2Machine* bound_machine_ = nullptr;
    Pgm2Machine* pt_mutable_owner_ = nullptr;

    bool jit_initialized_ = false;
    bool jit_has_decrypted_ = false;
    bool jit_tcm_active_ = false;
    uint32_t jit_itcm_base_ = 0xFFFFFFFFu;
    uint32_t jit_itcm_end_ = 0;
    bool pt_rom_mapped_ = false;
    bool jit_has_mainram_code_ = false;
    std::array<bool, kMainRamSize / 4096> jit_mainram_code_pages_{};
};

// Complete standalone PGM2 machine state & bus (orleg2_104cn).
// Can own its own Pgm2JitRuntime (default) or borrow a per-thread shared Pgm2JitRuntime.
class Pgm2Machine {
public:
    explicit Pgm2Machine(std::shared_ptr<RomSet> roms, bool create_own_runtime = true);
    ~Pgm2Machine();

    Pgm2Machine(const Pgm2Machine&) = delete;
    Pgm2Machine& operator=(const Pgm2Machine&) = delete;

    void reset();
    void step_frame();
    void step_frames(int count);
    void step_frame(Pgm2JitRuntime& runtime);
    void step_frames(int count, Pgm2JitRuntime& runtime);

    void save_snapshot(Pgm2MachineState& out) const;
    void load_snapshot(const Pgm2MachineState& snap);

    void set_p1_input(uint8_t p1_active_high_mask, bool start1 = false, bool coin1 = false) {
        bus_.set_p1_input(p1_active_high_mask, start1, coin1);
    }

    const Pgm2MachineState& state() const { return state_; }
    Pgm2MachineState& state() { return state_; }
    Pgm2Bus& bus() { return bus_; }

    uint32_t pc() const { return state_.cpu.regs[15]; }
    uint32_t cpsr() const { return state_.cpu.cpsr; }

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
    friend class Pgm2JitRuntime;

    static int mode_to_bank(uint32_t mode);
    void sync_state_from_jit(Dynarmic::A32::Jit& jit);
    void sync_jit_from_state(Dynarmic::A32::Jit& jit);
    void switch_mode(uint32_t new_mode);
    void deliver_irq_if_pending(Dynarmic::A32::Jit& jit);
    void raise_swi(Dynarmic::A32::Jit& jit);
    void handle_priv_insn(Dynarmic::A32::Jit& jit, uint32_t pc, uint32_t insn);
    void run_until(Pgm2JitRuntime& runtime, uint64_t target_cycle);

    std::shared_ptr<RomSet> roms_;
    Pgm2MachineState state_;
    Pgm2Bus bus_;
    std::unique_ptr<Pgm2JitRuntime> owned_runtime_;
    Pgm2JitRuntime* active_runtime_ = nullptr;
    Pgm2JitRuntime* last_runtime_ = nullptr;

    uint64_t next_event_cycle_ = 0;
    int64_t ticks_remaining_ = 0;
    uint32_t zero_poll_streak_ = 0;
    bool need_cache_clear_ = false;
    bool state_dirty_ = true;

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
