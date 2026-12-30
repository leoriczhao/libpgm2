// license:BSD-3-Clause
// copyright-holders:leoric

#include "pgm2_machine.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <stdexcept>

#include <dynarmic/frontend/A32/a32_ir_emitter.h>
#include <dynarmic/frontend/A32/a32_types.h>
#include <dynarmic/interface/A32/arch_version.h>
#include <dynarmic/ir/terminal.h>

#include "arm_priv_filter.hpp"

namespace pgm2 {

namespace {

inline bool arm_cond_passed(uint32_t cpsr, uint32_t cond) {
    const bool N = ((cpsr >> 31) & 1u) != 0u;
    const bool Z = ((cpsr >> 30) & 1u) != 0u;
    const bool C = ((cpsr >> 29) & 1u) != 0u;
    const bool V = ((cpsr >> 28) & 1u) != 0u;
    switch (cond & 0xFu) {
        case 0x0: return Z;
        case 0x1: return !Z;
        case 0x2: return C;
        case 0x3: return !C;
        case 0x4: return N;
        case 0x5: return !N;
        case 0x6: return V;
        case 0x7: return !V;
        case 0x8: return C && !Z;
        case 0x9: return !C || Z;
        case 0xA: return N == V;
        case 0xB: return N != V;
        case 0xC: return !Z && (N == V);
        case 0xD: return Z || (N != V);
        case 0xE: return true;
        default:  return true;
    }
}

inline uint32_t eval_shift(
    const std::array<uint32_t, 16>& regs,
    uint32_t pc,
    uint32_t cpsr,
    uint32_t insn,
    bool& carry_out
) {
    carry_out = ((cpsr >> 29) & 1u) != 0u;
    const bool is_imm = ((insn >> 25) & 1u) != 0u;
    if (is_imm) {
        const uint32_t imm = insn & 0xFFu;
        const uint32_t rot = ((insn >> 8) & 0xFu) * 2u;
        if (rot == 0u) {
            return imm;
        }
        const uint32_t res = std::rotr(imm, rot);
        carry_out = (res >> 31) != 0u;
        return res;
    }

    const uint32_t rm = insn & 0xFu;
    uint32_t val = (rm == 15u) ? (pc + 8u) : regs[rm];
    const uint32_t shift_type = (insn >> 5) & 3u;
    const bool reg_shift = ((insn >> 4) & 1u) != 0u;
    uint32_t amt = 0;

    if (!reg_shift) {
        amt = (insn >> 7) & 0x1Fu;
        switch (shift_type) {
            case 0:  // LSL
                if (amt == 0u) return val;
                carry_out = ((val >> (32u - amt)) & 1u) != 0u;
                return val << amt;
            case 1:  // LSR
                if (amt == 0u) {
                    carry_out = (val >> 31) != 0u;
                    return 0u;
                }
                carry_out = ((val >> (amt - 1u)) & 1u) != 0u;
                return val >> amt;
            case 2:  // ASR
                if (amt == 0u) {
                    const bool sign = (val >> 31) != 0u;
                    carry_out = sign;
                    return sign ? 0xFFFFFFFFu : 0u;
                }
                carry_out = ((static_cast<int32_t>(val) >> (amt - 1u)) & 1) != 0;
                return static_cast<uint32_t>(static_cast<int32_t>(val) >> amt);
            default:  // ROR / RRX
                if (amt == 0u) {
                    const uint32_t old_c = carry_out ? 1u : 0u;
                    carry_out = (val & 1u) != 0u;
                    return (old_c << 31) | (val >> 1);
                }
                carry_out = ((val >> (amt - 1u)) & 1u) != 0u;
                return std::rotr(val, amt);
        }
    }

    const uint32_t rs = (insn >> 8) & 0xFu;
    amt = regs[rs] & 0xFFu;
    if (amt == 0u) return val;
    switch (shift_type) {
        case 0:  // LSL
            if (amt < 32u) {
                carry_out = ((val >> (32u - amt)) & 1u) != 0u;
                return val << amt;
            }
            carry_out = (amt == 32u) && ((val & 1u) != 0u);
            return 0u;
        case 1:  // LSR
            if (amt < 32u) {
                carry_out = ((val >> (amt - 1u)) & 1u) != 0u;
                return val >> amt;
            }
            carry_out = (amt == 32u) && ((val >> 31) != 0u);
            return 0u;
        case 2:  // ASR
            if (amt < 32u) {
                carry_out = ((static_cast<int32_t>(val) >> (amt - 1u)) & 1) != 0;
                return static_cast<uint32_t>(static_cast<int32_t>(val) >> amt);
            }
            carry_out = (val >> 31) != 0u;
            return carry_out ? 0xFFFFFFFFu : 0u;
        default: {  // ROR
            const uint32_t r = amt & 31u;
            if (r == 0u) {
                carry_out = (val >> 31) != 0u;
                return val;
            }
            carry_out = ((val >> (r - 1u)) & 1u) != 0u;
            return std::rotr(val, r);
        }
    }
}

using PageTableArray = std::array<std::uint8_t*, Dynarmic::A32::UserConfig::NUM_PAGE_TABLE_ENTRIES>;

// Fill absolute-offset page table entries: Dynarmic indexes page_table[vaddr >> 12] + vaddr.
// Use uintptr_t arithmetic so host_ptr - guest_base avoids pointer-subtraction UB.
inline void map_abs_range(PageTableArray& pt, uint32_t guest_base, uint8_t* host_ptr, uint32_t size) {
    const std::uintptr_t biased = reinterpret_cast<std::uintptr_t>(host_ptr) - static_cast<std::uintptr_t>(guest_base);
    auto* const entry = reinterpret_cast<std::uint8_t*>(biased);
    std::fill_n(pt.data() + (guest_base >> 12), size >> 12, entry);
}

inline void clear_page_range(PageTableArray& pt, uint32_t guest_base, uint32_t size) {
    std::fill_n(pt.data() + (guest_base >> 12), size >> 12, nullptr);
}

}  // namespace

class Pgm2JitRuntime::Callbacks final : public Dynarmic::A32::UserCallbacks {
public:
    explicit Callbacks(Pgm2JitRuntime& rt) : rt_(rt) {}

    std::optional<std::uint32_t> MemoryReadCode(Dynarmic::A32::VAddr vaddr) override {
        auto* m = rt_.active_;
        if (vaddr >= 0x20000000u && vaddr <= 0x2007FFFFu) {
            const uint32_t page = (vaddr - 0x20000000u) >> 12;
            if (!rt_.jit_mainram_code_pages_[page]) {
                rt_.jit_mainram_code_pages_[page] = true;
                rt_.jit_has_mainram_code_ = true;
                (*rt_.page_table_)[(0x20000000u >> 12) + page] = nullptr;
            }
        }
        return m->bus_.read_code32(vaddr);
    }

    bool PreCodeReadHook(bool is_thumb, Dynarmic::A32::VAddr pc, Dynarmic::A32::IREmitter& ir) override {
        auto* m = rt_.active_;
        if (is_thumb) {
            // orleg2_104cn VBlank idle wait instruction: 0x1002FAEC: 6800 (ldr r0, [r0], r0=0x20020114)
            if (pc == 0x1002FAECu && m->bus_.read16(pc) == 0x6800u) {
                ir.BranchWritePC(ir.Imm32(pc));
                ir.CallSupervisor(ir.Imm32(kSpeedupTrapSvc));
                ir.SetTerm(Dynarmic::IR::Term::CheckHalt{Dynarmic::IR::Term::ReturnToDispatch{}});
                return false;
            }
            return true;
        }
        const uint32_t insn = m->bus_.read_code32(pc);
        if (is_privileged_arm_insn(insn)) {
            ir.BranchWritePC(ir.Imm32(pc));
            ir.CallSupervisor(ir.Imm32(kPrivTrapSvc));
            ir.SetTerm(Dynarmic::IR::Term::CheckHalt{Dynarmic::IR::Term::ReturnToDispatch{}});
            return false;
        }
        return true;
    }

    std::uint8_t MemoryRead8(Dynarmic::A32::VAddr vaddr) override {
        auto* m = rt_.active_;
        ++m->cb_reads_;
        return m->bus_.read8(vaddr);
    }
    std::uint16_t MemoryRead16(Dynarmic::A32::VAddr vaddr) override {
        auto* m = rt_.active_;
        ++m->cb_reads_;
        return m->bus_.read16(vaddr);
    }
    std::uint32_t MemoryRead32(Dynarmic::A32::VAddr vaddr) override {
        auto* m = rt_.active_;
        ++m->cb_reads_;
        return m->bus_.read32(vaddr);
    }
    std::uint64_t MemoryRead64(Dynarmic::A32::VAddr vaddr) override {
        auto* m = rt_.active_;
        ++m->cb_reads_;
        return m->bus_.read64(vaddr);
    }

    void MemoryWrite8(Dynarmic::A32::VAddr vaddr, std::uint8_t value) override {
        auto* m = rt_.active_;
        ++m->cb_writes_;
        m->bus_.write8(vaddr, value);
    }
    void MemoryWrite16(Dynarmic::A32::VAddr vaddr, std::uint16_t value) override {
        auto* m = rt_.active_;
        ++m->cb_writes_;
        m->bus_.write16(vaddr, value);
    }
    void MemoryWrite32(Dynarmic::A32::VAddr vaddr, std::uint32_t value) override {
        auto* m = rt_.active_;
        ++m->cb_writes_;
        m->bus_.write32(vaddr, value);
    }
    void MemoryWrite64(Dynarmic::A32::VAddr vaddr, std::uint64_t value) override {
        auto* m = rt_.active_;
        ++m->cb_writes_;
        m->bus_.write64(vaddr, value);
    }

    bool IsReadOnlyMemory(Dynarmic::A32::VAddr vaddr) override {
        const auto& st = rt_.active_->state_;
        if (vaddr < kInternalRomSize) return st.tcm.cp15_itcm_base != 0u;
        return (vaddr >= 0x10000000u && vaddr <= 0x10FFFFFFu) && st.has_decrypted;
    }

    void InterpreterFallback(Dynarmic::A32::VAddr pc, std::size_t) override {
        auto* m = rt_.active_;
        ++m->interpreter_fallbacks_;
        m->last_exception_pc_ = pc;
        m->last_exception_code_ = -2;
        rt_.jit_->HaltExecution();
    }

    void CallSVC(std::uint32_t swi) override {
        auto* m = rt_.active_;
        auto& jit = *rt_.jit_;
        if (swi == kPrivTrapSvc) {
            const uint32_t pc = jit.Regs()[15];
            const uint32_t insn = m->bus_.read_code32(pc);
            ++m->priv_traps_;
            m->handle_priv_insn(jit, pc, insn);
            return;
        }
        if (swi == kSpeedupTrapSvc) {
            auto& regs = jit.Regs();
            const uint32_t pc = regs[15];
            const uint32_t addr = regs[0];
            const uint32_t val = m->bus_.read32(addr);
            regs[0] = val;
            regs[15] = pc + 2u;  // advance past 16-bit Thumb ldr r0, [r0]
            const uint32_t v1 = *reinterpret_cast<const uint32_t*>(m->state_.mainram.data() + 0x20118u);
            if (addr == 0x20020114u && val == 0u && v1 == 0u && !(jit.Cpsr() & 0x80u)) {
                if (m->state_.elapsed_cycles < m->next_event_cycle_) {
                    m->executed_cycles_before_skip_ +=
                        (m->state_.elapsed_cycles - (m->next_event_cycle_ - kCyclesPerFrame));
                    m->state_.elapsed_cycles = m->next_event_cycle_;
                }
                m->ticks_remaining_ = 0;
                ++m->speedup_skips_;
                jit.HaltExecution();
            }
            return;
        }
        m->raise_swi(jit);
    }

    void ExceptionRaised(Dynarmic::A32::VAddr pc, Dynarmic::A32::Exception ex) override {
        const int code = static_cast<int>(ex);
        if (ex == Dynarmic::A32::Exception::PreloadData ||
            ex == Dynarmic::A32::Exception::PreloadInstruction ||
            ex == Dynarmic::A32::Exception::PreloadDataWithIntentToWrite) {
            return;
        }
        auto* m = rt_.active_;
        ++m->unexpected_exceptions_;
        m->last_exception_pc_ = pc;
        m->last_exception_code_ = code;
        rt_.jit_->HaltExecution();
    }

    void AddTicks(std::uint64_t ticks) override {
        auto* m = rt_.active_;
        m->state_.elapsed_cycles += ticks;
        m->ticks_remaining_ -= static_cast<int64_t>(ticks);
    }

    std::uint64_t GetTicksRemaining() override {
        auto* m = rt_.active_;
        return m->ticks_remaining_ > 0 ? static_cast<uint64_t>(m->ticks_remaining_) : 0ULL;
    }

private:
    Pgm2JitRuntime& rt_;
};

Pgm2JitRuntime::Pgm2JitRuntime(std::shared_ptr<RomSet> roms)
    : roms_(std::move(roms)),
      cp15_(std::make_shared<Arm946CP15>()),
      cb_(std::make_unique<Callbacks>(*this)),
      page_table_(std::make_unique<PageTableArray>()) {
    page_table_->fill(nullptr);

    Dynarmic::A32::UserConfig cfg{};
    cfg.callbacks = cb_.get();
    cfg.arch_version = Dynarmic::A32::ArchVersion::v5TE;
    cfg.coprocessors[15] = cp15_;
    cfg.page_table = page_table_.get();
    cfg.absolute_offset_page_table = true;
    cfg.detect_misaligned_access_via_page_table = 16 | 32 | 64;
    cfg.only_detect_misalignment_via_page_table_on_page_boundary = false;
    cfg.always_little_endian = true;
    cfg.code_cache_size = 16 * 1024 * 1024;

    jit_ = std::make_unique<Dynarmic::A32::Jit>(cfg);

    cp15_->set_invalidate_callback([this]() {
        if (active_) {
            active_->need_cache_clear_ = true;
        }
        if (jit_->IsExecuting()) {
            jit_->HaltExecution();
        }
    });
}

Pgm2JitRuntime::~Pgm2JitRuntime() = default;

void Pgm2JitRuntime::unbind_if(const Pgm2Machine* machine) {
    if (active_ == machine) {
        active_ = nullptr;
    }
    if (bound_machine_ == machine) {
        bound_machine_ = nullptr;
    }
    if (pt_mutable_owner_ == machine) {
        auto& pt = *page_table_;
        clear_page_range(pt, 0x02000000u, kDefaultSramSize);
        clear_page_range(pt, 0x20000000u, kMainRamSize);
        clear_page_range(pt, 0x30000000u, kSpVramSize);
        clear_page_range(pt, 0x30020000u, kBgVramSize);
        clear_page_range(pt, 0x30040000u, kFgVramSize);
        clear_page_range(pt, 0x30060000u, kSpPaletteSize);
        clear_page_range(pt, 0x30080000u, kBgPaletteSize);
        pt_mutable_owner_ = nullptr;
    }
}

void Pgm2JitRuntime::sync_page_table_for(Pgm2Machine& machine) {
    auto& pt = *page_table_;
    auto& st = machine.state_;
    const bool tcm_active = (st.tcm.cp15_itcm_size != 0u) || (st.tcm.cp15_dtcm_size != 0u);

    if (tcm_active) {
        if (pt_rom_mapped_) {
            clear_page_range(pt, 0x10000000u, kMainRomSize);
            pt_rom_mapped_ = false;
        }
        if (pt_mutable_owner_ != nullptr) {
            clear_page_range(pt, 0x02000000u, kDefaultSramSize);
            clear_page_range(pt, 0x20000000u, kMainRamSize);
            clear_page_range(pt, 0x30000000u, kSpVramSize);
            clear_page_range(pt, 0x30020000u, kBgVramSize);
            clear_page_range(pt, 0x30040000u, kFgVramSize);
            clear_page_range(pt, 0x30060000u, kSpPaletteSize);
            clear_page_range(pt, 0x30080000u, kBgPaletteSize);
            pt_mutable_owner_ = nullptr;
        }
        return;
    }

    // 16 MB decrypted main ROM (4,096 pages) is immutable and shared across all machines.
    if (st.has_decrypted && !pt_rom_mapped_) {
        map_abs_range(pt, 0x10000000u, roms_->mainrom_decrypted.data(), kMainRomSize);
        pt_rom_mapped_ = true;
    } else if (!st.has_decrypted && pt_rom_mapped_) {
        clear_page_range(pt, 0x10000000u, kMainRomSize);
        pt_rom_mapped_ = false;
    }

    // Only rewrite the 160 mutable pages (~1.28 KB) when switching to a different machine.
    if (pt_mutable_owner_ != &machine) {
        map_abs_range(pt, 0x02000000u, st.sram.data(), kDefaultSramSize);
        map_abs_range(pt, 0x20000000u, st.mainram.data(), kMainRamSize);
        if (jit_has_mainram_code_) {
            for (uint32_t p = 0; p < jit_mainram_code_pages_.size(); ++p) {
                if (jit_mainram_code_pages_[p]) {
                    pt[(0x20000000u >> 12) + p] = nullptr;
                }
            }
        }
        map_abs_range(pt, 0x30000000u, st.sp_videoram.data(), kSpVramSize);
        map_abs_range(pt, 0x30020000u, st.bg_videoram.data(), kBgVramSize);
        map_abs_range(pt, 0x30040000u, st.fg_videoram.data(), kFgVramSize);
        map_abs_range(pt, 0x30060000u, st.sp_palette.data(), kSpPaletteSize);
        map_abs_range(pt, 0x30080000u, st.bg_palette.data(), kBgPaletteSize);
        pt_mutable_owner_ = &machine;
    }
}

void Pgm2JitRuntime::clear_cache_and_remapping(Pgm2Machine& machine) {
    auto& st = machine.state_;
    const bool tcm_active = (st.tcm.cp15_itcm_size != 0u) || (st.tcm.cp15_dtcm_size != 0u);
    jit_mainram_code_pages_.fill(false);
    jit_has_mainram_code_ = false;
    pt_mutable_owner_ = nullptr;
    sync_page_table_for(machine);
    jit_->ClearCache();
    jit_initialized_ = true;
    jit_has_decrypted_ = st.has_decrypted;
    jit_tcm_active_ = tcm_active;
    jit_itcm_base_ = st.tcm.cp15_itcm_base;
    jit_itcm_end_ = st.tcm.cp15_itcm_end;
}

void Pgm2JitRuntime::invalidate_code_range(uint32_t addr, uint32_t len) {
    auto* m = active_;
    if (!m) return;
    if (addr >= m->state_.tcm.cp15_itcm_base && addr <= m->state_.tcm.cp15_itcm_end) {
        ++m->range_invalidates_;
        jit_->InvalidateCacheRange(addr, len);
    } else if (addr >= 0x20000000u && addr <= 0x2007FFFFu) {
        if (jit_mainram_code_pages_[(addr - 0x20000000u) >> 12]) {
            ++m->range_invalidates_;
            jit_->InvalidateCacheRange(addr, len);
        }
    }
}

void Pgm2JitRuntime::bind(Pgm2Machine& machine) {
    const bool same_binding =
        (bound_machine_ == &machine) &&
        (machine.last_runtime_ == this) &&
        !machine.state_dirty_;

    active_ = &machine;
    machine.active_runtime_ = this;
    machine.last_runtime_ = this;

    if (same_binding) {
        return;
    }

    auto& st = machine.state_;
    const bool tcm_active = (st.tcm.cp15_itcm_size != 0u) || (st.tcm.cp15_dtcm_size != 0u);
    cp15_->bind(st.tcm);

    if (!jit_initialized_) {
        jit_initialized_ = true;
        jit_has_decrypted_ = st.has_decrypted;
        jit_tcm_active_ = tcm_active;
        jit_itcm_base_ = st.tcm.cp15_itcm_base;
        jit_itcm_end_ = st.tcm.cp15_itcm_end;
        sync_page_table_for(machine);
    } else {
        const bool mode_changed =
            (jit_has_decrypted_ != st.has_decrypted) ||
            (jit_tcm_active_ != tcm_active) ||
            (tcm_active && (jit_itcm_base_ != st.tcm.cp15_itcm_base || jit_itcm_end_ != st.tcm.cp15_itcm_end));

        if (mode_changed) {
            clear_cache_and_remapping(machine);
        } else {
            if (jit_has_mainram_code_) {
                for (uint32_t p = 0; p < jit_mainram_code_pages_.size(); ++p) {
                    if (jit_mainram_code_pages_[p]) {
                        jit_->InvalidateCacheRange(0x20000000u + (p << 12), 4096u);
                    }
                }
                jit_mainram_code_pages_.fill(false);
                jit_has_mainram_code_ = false;
                // Force remapping of previously unmapped mainram code pages
                pt_mutable_owner_ = nullptr;
            }
            sync_page_table_for(machine);
        }
    }

    machine.sync_jit_from_state(*jit_);
    bound_machine_ = &machine;
    machine.state_dirty_ = false;
}

void Pgm2JitRuntime::unbind_active() {
    if (active_) {
        active_->active_runtime_ = nullptr;
        active_ = nullptr;
    }
}

Pgm2Machine::Pgm2Machine(std::shared_ptr<RomSet> roms, bool create_own_runtime)
    : roms_(std::move(roms)),
      bus_(*roms_, state_),
      owned_runtime_(create_own_runtime ? std::make_unique<Pgm2JitRuntime>(roms_) : nullptr) {
    bus_.aic().set_irq_callback([this](bool asserted) {
        state_.cpu.irq_line = asserted;
        if (asserted && active_runtime_) {
            auto& jit = *active_runtime_->jit_;
            if (jit.IsExecuting() && !(jit.Cpsr() & 0x80u)) {
                jit.HaltExecution();
            }
        }
    });

    bus_.set_decrypt_hook([this]() {
        need_cache_clear_ = true;
        if (active_runtime_ && active_runtime_->jit_->IsExecuting()) {
            active_runtime_->jit_->HaltExecution();
        }
    });

    bus_.set_code_write_hook([this](uint32_t addr, uint32_t len) {
        if (active_runtime_) {
            active_runtime_->invalidate_code_range(addr, len);
        }
    });

    bus_.set_poll_write_hook(nullptr);
    bus_.set_speedup_hook(nullptr);

    reset();
}

Pgm2Machine::~Pgm2Machine() {
    if (last_runtime_) {
        last_runtime_->unbind_if(this);
        last_runtime_ = nullptr;
    }
}

int Pgm2Machine::mode_to_bank(uint32_t mode) {
    switch (mode & 0x1Fu) {
        case 0x11: return 1;  // FIQ
        case 0x12: return 2;  // IRQ
        case 0x13: return 3;  // SVC
        case 0x17: return 4;  // ABT
        case 0x1B: return 5;  // UND
        default:   return 0;  // USR (0x10) / SYS (0x1F)
    }
}

void Pgm2Machine::sync_state_from_jit(Dynarmic::A32::Jit& jit) {
    state_.cpu.regs = jit.Regs();
    state_.cpu.cpsr = jit.Cpsr();
}

void Pgm2Machine::sync_jit_from_state(Dynarmic::A32::Jit& jit) {
    jit.Regs() = state_.cpu.regs;
    jit.SetCpsr(state_.cpu.cpsr);
}

void Pgm2Machine::switch_mode(uint32_t new_mode) {
    const uint32_t old_mode = state_.cpu.cpsr & 0x1Fu;
    const uint32_t nm = new_mode & 0x1Fu;
    const int old_bank = mode_to_bank(old_mode);
    const int new_bank = mode_to_bank(nm);

    if (old_bank != new_bank) {
        state_.cpu.r13_bank[old_bank] = state_.cpu.regs[13];
        state_.cpu.r14_bank[old_bank] = state_.cpu.regs[14];
        state_.cpu.regs[13] = state_.cpu.r13_bank[new_bank];
        state_.cpu.regs[14] = state_.cpu.r14_bank[new_bank];

        if (old_bank == 1) {
            for (int i = 0; i < 5; ++i) {
                state_.cpu.r8_fiq[i] = state_.cpu.regs[8 + i];
                state_.cpu.regs[8 + i] = state_.cpu.r8_usr[i];
            }
        } else if (new_bank == 1) {
            for (int i = 0; i < 5; ++i) {
                state_.cpu.r8_usr[i] = state_.cpu.regs[8 + i];
                state_.cpu.regs[8 + i] = state_.cpu.r8_fiq[i];
            }
        }
    }

    state_.cpu.cpsr = (state_.cpu.cpsr & ~0x1Fu) | nm;
}

void Pgm2Machine::reset() {
    bus_.reset();
    Arm946CP15::reset_state(state_.tcm);
    state_.cpu = Arm946CpuState{};
    state_.cpu.cpsr = 0x000000D3u;  // SVC, IRQ/FIQ disabled, ARM
    zero_poll_streak_ = 0;
    need_cache_clear_ = false;
    state_dirty_ = true;
    unexpected_exceptions_ = 0;
    interpreter_fallbacks_ = 0;
    priv_traps_ = 0;
    speedup_skips_ = 0;
    cache_clears_ = 0;
    range_invalidates_ = 0;
    executed_cycles_before_skip_ = 0;
    jit_runs_ = 0;
    cb_reads_ = 0;
    cb_writes_ = 0;
    last_exception_pc_ = 0;
    last_exception_code_ = -1;

    if (owned_runtime_) {
        owned_runtime_->jit_->Reset();
        owned_runtime_->clear_cache_and_remapping(*this);
        owned_runtime_->bound_machine_ = nullptr;
    }
}

void Pgm2Machine::save_snapshot(Pgm2MachineState& out) const {
    std::memcpy(&out, &state_, sizeof(Pgm2MachineState));
}

void Pgm2Machine::load_snapshot(const Pgm2MachineState& snap) {
    std::memcpy(&state_, &snap, sizeof(Pgm2MachineState));
    zero_poll_streak_ = 0;
    need_cache_clear_ = false;
    state_dirty_ = true;
}

void Pgm2Machine::deliver_irq_if_pending(Dynarmic::A32::Jit& jit) {
    sync_state_from_jit(jit);
    if (!state_.cpu.irq_line || (state_.cpu.cpsr & 0x80u) != 0u) {
        return;
    }

    const uint32_t old_cpsr = state_.cpu.cpsr;
    const uint32_t old_pc = state_.cpu.regs[15];
    const uint32_t vec_base = (state_.tcm.cp15_control & (1u << 13)) ? 0xFFFF0000u : 0x00000000u;

    switch_mode(0x12u);  // IRQ mode
    state_.cpu.spsr_bank[2] = old_cpsr;
    state_.cpu.regs[14] = old_pc + 4u;
    state_.cpu.cpsr |= 0x80u;      // Disable IRQ
    state_.cpu.cpsr &= ~0x20u;     // Clear T (ARM state)
    state_.cpu.regs[15] = vec_base + 0x18u;
    ++state_.cpu.irq_count;
    zero_poll_streak_ = 0;

    sync_jit_from_state(jit);
}

void Pgm2Machine::raise_swi(Dynarmic::A32::Jit& jit) {
    sync_state_from_jit(jit);
    const uint32_t old_cpsr = state_.cpu.cpsr;
    const uint32_t ret_addr = state_.cpu.regs[15];  // Dynarmic advances PC past SVC before CallSVC
    const uint32_t vec_base = (state_.tcm.cp15_control & (1u << 13)) ? 0xFFFF0000u : 0x00000000u;

    switch_mode(0x13u);  // SVC mode
    state_.cpu.spsr_bank[3] = old_cpsr;
    state_.cpu.regs[14] = ret_addr;
    state_.cpu.cpsr |= 0x80u;
    state_.cpu.cpsr &= ~0x20u;
    state_.cpu.regs[15] = vec_base + 0x08u;

    sync_jit_from_state(jit);
}

void Pgm2Machine::handle_priv_insn(Dynarmic::A32::Jit& jit, uint32_t pc, uint32_t insn) {
    sync_state_from_jit(jit);
    const uint32_t cond = (insn >> 28) & 0xFu;
    if (!arm_cond_passed(state_.cpu.cpsr, cond)) {
        state_.cpu.regs[15] = pc + 4u;
        sync_jit_from_state(jit);
        return;
    }

    const int cur_bank = mode_to_bank(state_.cpu.cpsr & 0x1Fu);

    // MSR (register or immediate)
    if ((insn & 0x0FB0FFF0u) == 0x0120F000u || (insn & 0x0FB0F000u) == 0x0320F000u) {
        const bool is_imm = ((insn >> 25) & 1u) != 0u;
        const bool is_spsr = ((insn >> 22) & 1u) != 0u;
        uint32_t val = 0;
        if (is_imm) {
            const uint32_t imm8 = insn & 0xFFu;
            const uint32_t rot = ((insn >> 8) & 0xFu) * 2u;
            val = (rot == 0u) ? imm8 : std::rotr(imm8, rot);
        } else {
            const uint32_t rm = insn & 0xFu;
            val = (rm == 15u) ? (pc + 8u) : state_.cpu.regs[rm];
        }

        uint32_t mask = 0;
        if (insn & (1u << 16)) mask |= 0x000000FFu;
        if (insn & (1u << 17)) mask |= 0x0000FF00u;
        if (insn & (1u << 18)) mask |= 0x00FF0000u;
        if (insn & (1u << 19)) mask |= 0xFF000000u;

        if (is_spsr) {
            if (cur_bank != 0) {
                state_.cpu.spsr_bank[cur_bank] = (state_.cpu.spsr_bank[cur_bank] & ~mask) | (val & mask);
            }
        } else {
            const uint32_t priv_mask = ((state_.cpu.cpsr & 0x1Fu) == 0x10u) ? 0xF80F0000u : 0xF80F03FFu;
            const uint32_t eff_mask = mask & priv_mask;
            const uint32_t next_cpsr = (state_.cpu.cpsr & ~eff_mask) | (val & eff_mask);
            if ((next_cpsr & 0x1Fu) != (state_.cpu.cpsr & 0x1Fu)) {
                switch_mode(next_cpsr & 0x1Fu);
            }
            state_.cpu.cpsr = (next_cpsr & ~0x1Fu) | (state_.cpu.cpsr & 0x1Fu);
        }
        state_.cpu.regs[15] = pc + 4u;
        sync_jit_from_state(jit);
        if (state_.cpu.irq_line && !(state_.cpu.cpsr & 0x80u)) {
            jit.HaltExecution();
        }
        return;
    }

    // MRS Rd, SPSR
    if ((insn & 0x0FFF0FFFu) == 0x014F0000u) {
        const uint32_t rd = (insn >> 12) & 0xFu;
        if (rd != 15u) {
            state_.cpu.regs[rd] = (cur_bank != 0) ? state_.cpu.spsr_bank[cur_bank] : state_.cpu.cpsr;
        }
        state_.cpu.regs[15] = pc + 4u;
        sync_jit_from_state(jit);
        return;
    }

    // LDM^ / STM^
    if ((insn & 0x0E400000u) == 0x08400000u) {
        const bool P = ((insn >> 24) & 1u) != 0u;
        const bool U = ((insn >> 23) & 1u) != 0u;
        const bool W = ((insn >> 21) & 1u) != 0u;
        const bool L = ((insn >> 20) & 1u) != 0u;
        const uint32_t rn = (insn >> 16) & 0xFu;
        const uint32_t reg_list = insn & 0xFFFFu;
        const uint32_t count = static_cast<uint32_t>(std::popcount(reg_list));
        const uint32_t base = state_.cpu.regs[rn];
        uint32_t addr = base;
        if (U) {
            addr = P ? (base + 4u) : base;
        } else {
            addr = P ? (base - count * 4u) : (base - count * 4u + 4u);
        }

        const bool has_pc = L && ((reg_list & (1u << 15)) != 0u);
        uint32_t new_pc = pc + 4u;

        // Access user bank registers when !has_pc
        auto read_user_reg = [&](uint32_t r) -> uint32_t {
            if (r == 15u) return pc + 8u;
            if (cur_bank == 1 && r >= 8u && r <= 12u) return state_.cpu.r8_usr[r - 8u];
            if (r == 13u && cur_bank != 0) return state_.cpu.r13_bank[0];
            if (r == 14u && cur_bank != 0) return state_.cpu.r14_bank[0];
            return state_.cpu.regs[r];
        };
        auto write_user_reg = [&](uint32_t r, uint32_t v) {
            if (cur_bank == 1 && r >= 8u && r <= 12u) {
                state_.cpu.r8_usr[r - 8u] = v;
            } else if (r == 13u && cur_bank != 0) {
                state_.cpu.r13_bank[0] = v;
            } else if (r == 14u && cur_bank != 0) {
                state_.cpu.r14_bank[0] = v;
            } else {
                state_.cpu.regs[r] = v;
            }
        };

        for (uint32_t r = 0; r < 16u; ++r) {
            if ((reg_list & (1u << r)) == 0u) continue;
            if (L) {
                const uint32_t v = bus_.read32(addr & ~3u);
                if (has_pc) {
                    if (r == 15u) new_pc = v;
                    else state_.cpu.regs[r] = v;
                } else {
                    write_user_reg(r, v);
                }
            } else {
                bus_.write32(addr & ~3u, read_user_reg(r));
            }
            addr += 4u;
        }

        if (W && !(L && ((reg_list & (1u << rn)) != 0u))) {
            state_.cpu.regs[rn] = U ? (base + count * 4u) : (base - count * 4u);
        }

        if (has_pc) {
            if (cur_bank != 0) {
                const uint32_t spsr = state_.cpu.spsr_bank[cur_bank];
                if ((spsr & 0x1Fu) != (state_.cpu.cpsr & 0x1Fu)) {
                    switch_mode(spsr & 0x1Fu);
                }
                state_.cpu.cpsr = spsr;
            }
            state_.cpu.regs[15] = (state_.cpu.cpsr & 0x20u) ? (new_pc & ~1u) : (new_pc & ~3u);
        } else {
            state_.cpu.regs[15] = pc + 4u;
        }

        sync_jit_from_state(jit);
        if (state_.cpu.irq_line && !(state_.cpu.cpsr & 0x80u)) {
            jit.HaltExecution();
        }
        return;
    }

    // Data-processing with S=1 and Rd=15 (e.g., SUBS PC, LR, #4; MOVS PC, LR)
    if ((insn & 0x0C10F000u) == 0x0010F000u) {
        const uint32_t op = (insn >> 21) & 0xFu;
        const uint32_t rn = (insn >> 16) & 0xFu;
        const uint32_t a = (rn == 15u) ? (pc + 8u) : state_.cpu.regs[rn];
        bool shift_c = false;
        const uint32_t b = eval_shift(state_.cpu.regs, pc, state_.cpu.cpsr, insn, shift_c);
        const uint32_t c_in = ((state_.cpu.cpsr >> 29) & 1u);

        uint32_t res = 0;
        switch (op) {
            case 0x0: res = a & b; break;                      // AND
            case 0x1: res = a ^ b; break;                      // EOR
            case 0x2: res = a - b; break;                      // SUB
            case 0x3: res = b - a; break;                      // RSB
            case 0x4: res = a + b; break;                      // ADD
            case 0x5: res = a + b + c_in; break;               // ADC
            case 0x6: res = a - b - (1u - c_in); break;        // SBC
            case 0x7: res = b - a - (1u - c_in); break;        // RSC
            case 0xC: res = a | b; break;                      // ORR
            case 0xD: res = b; break;                          // MOV
            case 0xE: res = a & ~b; break;                     // BIC
            case 0xF: res = ~b; break;                         // MVN
            default:  res = pc + 4u; break;
        }

        if (cur_bank != 0) {
            const uint32_t spsr = state_.cpu.spsr_bank[cur_bank];
            if ((spsr & 0x1Fu) != (state_.cpu.cpsr & 0x1Fu)) {
                switch_mode(spsr & 0x1Fu);
            }
            state_.cpu.cpsr = spsr;
        }
        state_.cpu.regs[15] = (state_.cpu.cpsr & 0x20u) ? (res & ~1u) : (res & ~3u);
        sync_jit_from_state(jit);
        if (state_.cpu.irq_line && !(state_.cpu.cpsr & 0x80u)) {
            jit.HaltExecution();
        }
        return;
    }

    // Fallback (should not happen if filter matches handlers)
    ++unexpected_exceptions_;
    last_exception_pc_ = pc;
    last_exception_code_ = -3;
    jit.HaltExecution();
}

void Pgm2Machine::run_until(Pgm2JitRuntime& runtime, uint64_t target_cycle) {
    auto& jit = *runtime.jit_;
    next_event_cycle_ = target_cycle;
    int safety_iters = 0;

    while (state_.elapsed_cycles < target_cycle &&
           unexpected_exceptions_ == 0 &&
           interpreter_fallbacks_ == 0) {
        if (need_cache_clear_) {
            need_cache_clear_ = false;
            ++cache_clears_;
            runtime.clear_cache_and_remapping(*this);
        }

        deliver_irq_if_pending(jit);

        const uint64_t rem = target_cycle - state_.elapsed_cycles;
        ticks_remaining_ = static_cast<int64_t>(rem);
        jit.ClearHalt();
        ++jit_runs_;
        jit.Run();

        if (++safety_iters > 200000) {
            // Guard against zero-tick infinite halt loops during bring-up
            ++unexpected_exceptions_;
            last_exception_pc_ = jit.Regs()[15];
            last_exception_code_ = -4;
            break;
        }
    }
    sync_state_from_jit(jit);
}

void Pgm2Machine::step_frame(Pgm2JitRuntime& runtime) {
    runtime.bind(*this);
    const uint64_t frame_end = state_.elapsed_cycles + kCyclesPerFrame;
    zero_poll_streak_ = 0;

    while (state_.elapsed_cycles < frame_end &&
           unexpected_exceptions_ == 0 &&
           interpreter_fallbacks_ == 0) {
        bus_.check_mcu_timer();
        uint64_t next_ev = frame_end;
        if (state_.mcu_timer_active && state_.mcu_timer_target_cycle < next_ev) {
            next_ev = std::max<uint64_t>(state_.mcu_timer_target_cycle, state_.elapsed_cycles + 1u);
        }
        run_until(runtime, next_ev);
        bus_.check_mcu_timer();
    }

    if (unexpected_exceptions_ == 0 && interpreter_fallbacks_ == 0) {
        ++state_.cpu.vblank_count;
        bus_.aic().set_irq(12, true);
    }
    runtime.unbind_active();
}

void Pgm2Machine::step_frames(int count, Pgm2JitRuntime& runtime) {
    for (int i = 0; i < count; ++i) {
        step_frame(runtime);
        if (unexpected_exceptions_ != 0 || interpreter_fallbacks_ != 0) {
            break;
        }
    }
}

void Pgm2Machine::step_frame() {
    if (!owned_runtime_) {
        throw std::logic_error("Pgm2Machine created without owned runtime; pass a Pgm2JitRuntime to step_frame()");
    }
    step_frame(*owned_runtime_);
}

void Pgm2Machine::step_frames(int count) {
    if (!owned_runtime_) {
        throw std::logic_error("Pgm2Machine created without owned runtime; pass a Pgm2JitRuntime to step_frames()");
    }
    step_frames(count, *owned_runtime_);
}

}  // namespace pgm2
