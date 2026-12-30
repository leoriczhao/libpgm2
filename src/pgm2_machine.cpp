// license:BSD-3-Clause
// copyright-holders:leoric

#include "pgm2_machine.hpp"

#include <algorithm>
#include <bit>
#include <cstring>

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

}  // namespace

class Pgm2Machine::Callbacks final : public Dynarmic::A32::UserCallbacks {
public:
    explicit Callbacks(Pgm2Machine& owner) : owner_(owner) {}

    std::optional<std::uint32_t> MemoryReadCode(Dynarmic::A32::VAddr vaddr) override {
        if (vaddr >= 0x20000000u && vaddr <= 0x2007FFFFu) {
            owner_.mainram_code_pages_[(vaddr - 0x20000000u) >> 12] = true;
        }
        return owner_.bus_.read_code32(vaddr);
    }

    bool PreCodeReadHook(bool is_thumb, Dynarmic::A32::VAddr pc, Dynarmic::A32::IREmitter& ir) override {
        if (is_thumb) {
            // orleg2_104cn VBlank idle wait instruction: 0x1002FAEC: 6800 (ldr r0, [r0], r0=0x20020114)
            if (pc == 0x1002FAECu && owner_.bus_.read16(pc) == 0x6800u) {
                ir.BranchWritePC(ir.Imm32(pc));
                ir.CallSupervisor(ir.Imm32(kSpeedupTrapSvc));
                ir.SetTerm(Dynarmic::IR::Term::CheckHalt{Dynarmic::IR::Term::ReturnToDispatch{}});
                return false;
            }
            return true;
        }
        const uint32_t insn = owner_.bus_.read_code32(pc);
        if (is_privileged_arm_insn(insn)) {
            ir.BranchWritePC(ir.Imm32(pc));
            ir.CallSupervisor(ir.Imm32(kPrivTrapSvc));
            ir.SetTerm(Dynarmic::IR::Term::CheckHalt{Dynarmic::IR::Term::ReturnToDispatch{}});
            return false;
        }
        return true;
    }

    std::uint8_t MemoryRead8(Dynarmic::A32::VAddr vaddr) override { ++owner_.cb_reads_; return owner_.bus_.read8(vaddr); }
    std::uint16_t MemoryRead16(Dynarmic::A32::VAddr vaddr) override { ++owner_.cb_reads_; return owner_.bus_.read16(vaddr); }
    std::uint32_t MemoryRead32(Dynarmic::A32::VAddr vaddr) override { ++owner_.cb_reads_; return owner_.bus_.read32(vaddr); }
    std::uint64_t MemoryRead64(Dynarmic::A32::VAddr vaddr) override { ++owner_.cb_reads_; return owner_.bus_.read64(vaddr); }

    void MemoryWrite8(Dynarmic::A32::VAddr vaddr, std::uint8_t value) override { ++owner_.cb_writes_; owner_.bus_.write8(vaddr, value); }
    void MemoryWrite16(Dynarmic::A32::VAddr vaddr, std::uint16_t value) override { ++owner_.cb_writes_; owner_.bus_.write16(vaddr, value); }
    void MemoryWrite32(Dynarmic::A32::VAddr vaddr, std::uint32_t value) override { ++owner_.cb_writes_; owner_.bus_.write32(vaddr, value); }
    void MemoryWrite64(Dynarmic::A32::VAddr vaddr, std::uint64_t value) override { ++owner_.cb_writes_; owner_.bus_.write64(vaddr, value); }

    bool IsReadOnlyMemory(Dynarmic::A32::VAddr vaddr) override {
        if (vaddr < kInternalRomSize) return owner_.state_.tcm.cp15_itcm_base != 0u;
        return (vaddr >= 0x10000000u && vaddr <= 0x10FFFFFFu) && owner_.state_.has_decrypted;
    }

    void InterpreterFallback(Dynarmic::A32::VAddr pc, std::size_t) override {
        ++owner_.interpreter_fallbacks_;
        owner_.last_exception_pc_ = pc;
        owner_.last_exception_code_ = -2;
        owner_.jit_->HaltExecution();
    }

    void CallSVC(std::uint32_t swi) override {
        if (swi == kPrivTrapSvc) {
            const uint32_t pc = owner_.jit_->Regs()[15];
            const uint32_t insn = owner_.bus_.read_code32(pc);
            ++owner_.priv_traps_;
            owner_.handle_priv_insn(pc, insn);
            return;
        }
        if (swi == kSpeedupTrapSvc) {
            auto& regs = owner_.jit_->Regs();
            const uint32_t pc = regs[15];
            const uint32_t addr = regs[0];
            const uint32_t val = owner_.bus_.read32(addr);
            regs[0] = val;
            regs[15] = pc + 2u;  // advance past 16-bit Thumb ldr r0, [r0]
            const uint32_t v1 = *reinterpret_cast<const uint32_t*>(owner_.state_.mainram.data() + 0x20118u);
            if (addr == 0x20020114u && val == 0u && v1 == 0u && !(owner_.jit_->Cpsr() & 0x80u)) {
                if (owner_.state_.elapsed_cycles < owner_.next_event_cycle_) {
                    owner_.executed_cycles_before_skip_ +=
                        (owner_.state_.elapsed_cycles - (owner_.next_event_cycle_ - kCyclesPerFrame));
                    owner_.state_.elapsed_cycles = owner_.next_event_cycle_;
                }
                owner_.ticks_remaining_ = 0;
                ++owner_.speedup_skips_;
                owner_.jit_->HaltExecution();
            }
            return;
        }
        owner_.raise_swi();
    }

    void ExceptionRaised(Dynarmic::A32::VAddr pc, Dynarmic::A32::Exception ex) override {
        const int code = static_cast<int>(ex);
        if (ex == Dynarmic::A32::Exception::PreloadData ||
            ex == Dynarmic::A32::Exception::PreloadInstruction ||
            ex == Dynarmic::A32::Exception::PreloadDataWithIntentToWrite) {
            return;
        }
        ++owner_.unexpected_exceptions_;
        owner_.last_exception_pc_ = pc;
        owner_.last_exception_code_ = code;
        owner_.jit_->HaltExecution();
    }

    void AddTicks(std::uint64_t ticks) override {
        owner_.state_.elapsed_cycles += ticks;
        owner_.ticks_remaining_ -= static_cast<int64_t>(ticks);
    }

    std::uint64_t GetTicksRemaining() override {
        return owner_.ticks_remaining_ > 0 ? static_cast<uint64_t>(owner_.ticks_remaining_) : 0ULL;
    }

private:
    Pgm2Machine& owner_;
};

Pgm2Machine::Pgm2Machine(std::shared_ptr<RomSet> roms)
    : roms_(std::move(roms)),
      bus_(*roms_, state_),
      cp15_(std::make_shared<Arm946CP15>(state_.tcm)),
      cb_(std::make_unique<Callbacks>(*this)),
      page_table_(std::make_unique<std::array<std::uint8_t*, Dynarmic::A32::UserConfig::NUM_PAGE_TABLE_ENTRIES>>()) {
    page_table_->fill(nullptr);

    Dynarmic::A32::UserConfig cfg{};
    cfg.callbacks = cb_.get();
    cfg.arch_version = Dynarmic::A32::ArchVersion::v5TE;
    cfg.coprocessors[15] = cp15_;
    cfg.page_table = page_table_.get();
    cfg.absolute_offset_page_table = false;
    cfg.detect_misaligned_access_via_page_table = 16 | 32 | 64;
    cfg.only_detect_misalignment_via_page_table_on_page_boundary = false;
    cfg.always_little_endian = true;
    cfg.code_cache_size = 16 * 1024 * 1024;

    jit_ = std::make_unique<Dynarmic::A32::Jit>(cfg);

    bus_.aic().set_irq_callback([this](bool asserted) {
        state_.cpu.irq_line = asserted;
        if (asserted && jit_->IsExecuting() && !(jit_->Cpsr() & 0x80u)) {
            jit_->HaltExecution();
        }
    });

    bus_.set_decrypt_hook([this]() {
        need_cache_clear_ = true;
        if (jit_->IsExecuting()) {
            jit_->HaltExecution();
        }
    });

    bus_.set_code_write_hook([this](uint32_t addr, uint32_t len) {
        if (addr >= state_.tcm.cp15_itcm_base && addr <= state_.tcm.cp15_itcm_end) {
            ++range_invalidates_;
            jit_->InvalidateCacheRange(addr, len);
        } else if (addr >= 0x20000000u && addr <= 0x2007FFFFu) {
            if (mainram_code_pages_[(addr - 0x20000000u) >> 12]) {
                ++range_invalidates_;
                jit_->InvalidateCacheRange(addr, len);
            }
        }
    });

    bus_.set_poll_write_hook(nullptr);
    bus_.set_speedup_hook(nullptr);

    cp15_->set_invalidate_callback([this]() {
        need_cache_clear_ = true;
        if (jit_->IsExecuting()) {
            jit_->HaltExecution();
        }
    });

    reset();
}

Pgm2Machine::~Pgm2Machine() = default;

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

void Pgm2Machine::sync_state_from_jit() {
    state_.cpu.regs = jit_->Regs();
    state_.cpu.cpsr = jit_->Cpsr();
}

void Pgm2Machine::rebuild_page_table() {
    auto& pt = *page_table_;
    auto map_range = [&](uint32_t base, uint8_t* ptr, uint32_t size) {
        const uint32_t pages = size >> 12;
        const uint32_t first = base >> 12;
        for (uint32_t i = 0; i < pages; ++i) {
            pt[first + i] = ptr + (i << 12);
        }
    };

    // Only map regions when not shadowed by ITCM/DTCM; keep 0x20020 unmapped so orleg2_speedup fires.
    // Keep ROM pages unmapped? No, only map ROM after decrypt (game never writes to 0x10000000+).
    auto clear_range = [&](uint32_t base, uint32_t size) {
        const uint32_t pages = size >> 12;
        const uint32_t first = base >> 12;
        for (uint32_t i = 0; i < pages; ++i) {
            pt[first + i] = nullptr;
        }
    };

    clear_range(0x00000000u, kInternalRomSize);
    clear_range(0x02000000u, kDefaultSramSize);
    clear_range(0x10000000u, kMainRomSize);
    clear_range(0x20000000u, kMainRamSize);
    clear_range(0x30000000u, 0x000C0000u);

    const bool tcm_active = (state_.tcm.cp15_itcm_size != 0u) || (state_.tcm.cp15_dtcm_size != 0u);
    if (!tcm_active) {
        map_range(0x02000000u, state_.sram.data(), kDefaultSramSize);
        if (state_.has_decrypted) {
            map_range(0x10000000u, roms_->mainrom_decrypted.data(), kMainRomSize);
        }
        map_range(0x20000000u, state_.mainram.data(), kMainRamSize);
        // Map mainram pages with active JIT code as nullptr only if needed.
        for (uint32_t p = 0; p < mainram_code_pages_.size(); ++p) {
            if (mainram_code_pages_[p]) {
                pt[(0x20000000u >> 12) + p] = nullptr;
            }
        }
        map_range(0x30000000u, state_.sp_videoram.data(), kSpVramSize);
        map_range(0x30020000u, state_.bg_videoram.data(), kBgVramSize);
        map_range(0x30040000u, state_.fg_videoram.data(), kFgVramSize);
        map_range(0x30060000u, state_.sp_palette.data(), kSpPaletteSize);
        map_range(0x30080000u, state_.bg_palette.data(), kBgPaletteSize);
    }
}

void Pgm2Machine::sync_jit_from_state() {
    jit_->Regs() = state_.cpu.regs;
    jit_->SetCpsr(state_.cpu.cpsr);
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
    cp15_->reset();
    state_.cpu = Arm946CpuState{};
    state_.cpu.cpsr = 0x000000D3u;  // SVC, IRQ/FIQ disabled, ARM
    mainram_code_pages_.fill(false);
    zero_poll_streak_ = 0;
    need_cache_clear_ = false;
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

    rebuild_page_table();
    jit_->ClearCache();
    jit_->Reset();
    sync_jit_from_state();
}

void Pgm2Machine::save_snapshot(Pgm2MachineState& out) const {
    auto* self = const_cast<Pgm2Machine*>(this);
    self->sync_state_from_jit();
    std::memcpy(&out, &state_, sizeof(Pgm2MachineState));
}

void Pgm2Machine::load_snapshot(const Pgm2MachineState& snap) {
    const uint32_t old_itcm_base = state_.tcm.cp15_itcm_base;
    const uint32_t old_itcm_end = state_.tcm.cp15_itcm_end;
    const uint32_t old_itcm_size = state_.tcm.cp15_itcm_size;
    const uint32_t old_dtcm_base = state_.tcm.cp15_dtcm_base;
    const uint32_t old_dtcm_end = state_.tcm.cp15_dtcm_end;
    const uint32_t old_dtcm_size = state_.tcm.cp15_dtcm_size;
    const bool old_dec = state_.has_decrypted;

    std::memcpy(&state_, &snap, sizeof(Pgm2MachineState));
    sync_jit_from_state();
    zero_poll_streak_ = 0;
    need_cache_clear_ = false;

    if (old_itcm_base != state_.tcm.cp15_itcm_base ||
        old_itcm_end != state_.tcm.cp15_itcm_end ||
        old_itcm_size != state_.tcm.cp15_itcm_size ||
        old_dtcm_base != state_.tcm.cp15_dtcm_base ||
        old_dtcm_end != state_.tcm.cp15_dtcm_end ||
        old_dtcm_size != state_.tcm.cp15_dtcm_size ||
        old_dec != state_.has_decrypted) {
        mainram_code_pages_.fill(false);
        rebuild_page_table();
        jit_->ClearCache();
    } else {
        for (uint32_t p = 0; p < mainram_code_pages_.size(); ++p) {
            if (mainram_code_pages_[p]) {
                jit_->InvalidateCacheRange(0x20000000u + (p << 12), 4096u);
            }
        }
    }
}

void Pgm2Machine::deliver_irq_if_pending() {
    sync_state_from_jit();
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

    sync_jit_from_state();
}

void Pgm2Machine::raise_swi() {
    sync_state_from_jit();
    const uint32_t old_cpsr = state_.cpu.cpsr;
    const uint32_t ret_addr = state_.cpu.regs[15];  // Dynarmic advances PC past SVC before CallSVC
    const uint32_t vec_base = (state_.tcm.cp15_control & (1u << 13)) ? 0xFFFF0000u : 0x00000000u;

    switch_mode(0x13u);  // SVC mode
    state_.cpu.spsr_bank[3] = old_cpsr;
    state_.cpu.regs[14] = ret_addr;
    state_.cpu.cpsr |= 0x80u;
    state_.cpu.cpsr &= ~0x20u;
    state_.cpu.regs[15] = vec_base + 0x08u;

    sync_jit_from_state();
}

void Pgm2Machine::handle_priv_insn(uint32_t pc, uint32_t insn) {
    sync_state_from_jit();
    const uint32_t cond = (insn >> 28) & 0xFu;
    if (!arm_cond_passed(state_.cpu.cpsr, cond)) {
        state_.cpu.regs[15] = pc + 4u;
        sync_jit_from_state();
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
        sync_jit_from_state();
        if (state_.cpu.irq_line && !(state_.cpu.cpsr & 0x80u)) {
            jit_->HaltExecution();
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
        sync_jit_from_state();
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

        sync_jit_from_state();
        if (state_.cpu.irq_line && !(state_.cpu.cpsr & 0x80u)) {
            jit_->HaltExecution();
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
        sync_jit_from_state();
        if (state_.cpu.irq_line && !(state_.cpu.cpsr & 0x80u)) {
            jit_->HaltExecution();
        }
        return;
    }

    // Fallback (should not happen if filter matches handlers)
    ++unexpected_exceptions_;
    last_exception_pc_ = pc;
    last_exception_code_ = -3;
    jit_->HaltExecution();
}

void Pgm2Machine::run_until(uint64_t target_cycle) {
    next_event_cycle_ = target_cycle;
    int safety_iters = 0;

    while (state_.elapsed_cycles < target_cycle &&
           unexpected_exceptions_ == 0 &&
           interpreter_fallbacks_ == 0) {
        if (need_cache_clear_) {
            need_cache_clear_ = false;
            ++cache_clears_;
            rebuild_page_table();
            jit_->ClearCache();
        }

        deliver_irq_if_pending();

        const uint64_t rem = target_cycle - state_.elapsed_cycles;
        ticks_remaining_ = static_cast<int64_t>(rem);
        jit_->ClearHalt();
        ++jit_runs_;
        jit_->Run();

        if (++safety_iters > 200000) {
            // Guard against zero-tick infinite halt loops during bring-up
            ++unexpected_exceptions_;
            last_exception_pc_ = pc();
            last_exception_code_ = -4;
            break;
        }
    }
    sync_state_from_jit();
}

void Pgm2Machine::step_frame() {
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
        run_until(next_ev);
        bus_.check_mcu_timer();
    }

    if (unexpected_exceptions_ == 0 && interpreter_fallbacks_ == 0) {
        ++state_.cpu.vblank_count;
        bus_.aic().set_irq(12, true);
    }
}

void Pgm2Machine::step_frames(int count) {
    for (int i = 0; i < count; ++i) {
        step_frame();
        if (unexpected_exceptions_ != 0 || interpreter_fallbacks_ != 0) {
            break;
        }
    }
}

}  // namespace pgm2
