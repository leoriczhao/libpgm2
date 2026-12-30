// license:BSD-3-Clause
// copyright-holders:David Haywood, Xing Xing, Andreas Naive, leoric
// PGM2 memory map, sprite key transform, and MCU HLE ported from MAME 0.264 src/mame/igs/pgm2.cpp
#pragma once

#include <array>
#include <cstdint>
#include <functional>

#include "arm_aic.hpp"
#include "arm_cp15.hpp"
#include "rom_loader.hpp"

namespace pgm2 {

constexpr uint32_t kMainRamSize    = 0x00080000;  // 512 KB
constexpr uint32_t kSpVramSize     = 0x00002000;  // 8 KB
constexpr uint32_t kBgVramSize     = 0x00002000;  // 8 KB
constexpr uint32_t kFgVramSize     = 0x00006000;  // 24 KB
constexpr uint32_t kSpPaletteSize  = 0x00004000;  // 16 KB
constexpr uint32_t kBgPaletteSize  = 0x00002000;  // 8 KB
constexpr uint32_t kTxPaletteSize  = 0x00000800;  // 2 KB
constexpr uint32_t kSpZoomSize     = 0x00000200;  // 512 B
constexpr uint32_t kLineRamSize    = 0x00000400;  // 1 KB (mirrored across 0x10000)
constexpr uint32_t kShareRamSize   = 0x00000100;  // 256 B (two 128 B banks)

constexpr uint64_t kCpuClockHz     = 100000000ULL;
constexpr uint64_t kCyclesPerFrame = 1692620ULL;   // round(100e6 / 59.08)

// Bank indices: 0=USR/SYS, 1=FIQ, 2=IRQ, 3=SVC, 4=ABT, 5=UND
struct Arm946CpuState {
    std::array<uint32_t, 16> regs{};
    uint32_t cpsr = 0x000000D3u;  // SVC mode, IRQ/FIQ disabled, ARM state
    std::array<uint32_t, 5> r8_usr{};
    std::array<uint32_t, 5> r8_fiq{};
    std::array<uint32_t, 6> r13_bank{};
    std::array<uint32_t, 6> r14_bank{};
    std::array<uint32_t, 6> spsr_bank{};
    bool irq_line = false;
    uint64_t vblank_count = 0;
    uint64_t irq_count = 0;
};

// Compact, trivially copyable mutable machine state (~1.1 MB) for O(1) memcpy resets.
struct Pgm2MachineState {
    Arm946CpuState cpu{};
    Arm946TcmState tcm{};

    std::array<uint8_t, kDefaultSramSize> sram{};
    std::array<uint8_t, kMainRamSize> mainram{};
    std::array<uint8_t, kSpVramSize> sp_videoram{};
    std::array<uint8_t, kBgVramSize> bg_videoram{};
    std::array<uint8_t, kFgVramSize> fg_videoram{};
    std::array<uint8_t, kSpPaletteSize> sp_palette{};
    std::array<uint8_t, kBgPaletteSize> bg_palette{};
    std::array<uint8_t, kTxPaletteSize> tx_palette{};
    std::array<uint8_t, kSpZoomSize> sp_zoom{};
    std::array<uint8_t, kLineRamSize> lineram{};
    std::array<uint8_t, kShareRamSize> shareram{};

    uint32_t bgscroll = 0;
    uint32_t fgscroll = 0;
    uint32_t vidmode = 0;
    uint32_t unk30120014 = 0;
    uint16_t share_bank = 0;
    uint32_t sprite_key = 0;
    uint32_t real_sprite_key = 0;
    uint8_t ymz774_cur_reg = 0;

    std::array<uint32_t, 8> mcu_regs{};
    uint32_t mcu_result0 = 0;
    uint32_t mcu_result1 = 0;
    uint8_t mcu_last_cmd = 0;
    bool mcu_timer_active = false;
    uint64_t mcu_timer_target_cycle = 0;

    std::array<uint8_t, 0x100> encryption_table{};
    bool has_decrypted = false;

    uint32_t inputs0 = 0xFFFFFFFFu;
    uint32_t inputs1 = 0xFFFFFFFFu;
    uint64_t elapsed_cycles = 0;

    ArmAicState aic{};
};

class Pgm2Bus {
public:
    using SpeedupHook = std::function<void()>;
    using DecryptHook = std::function<void()>;
    using CodeWriteHook = std::function<void(uint32_t addr, uint32_t len)>;
    using MainRamPollWriteHook = std::function<void()>;

    Pgm2Bus(RomSet& roms, Pgm2MachineState& state);

    void reset();

    uint8_t read8(uint32_t addr);
    uint16_t read16(uint32_t addr);
    uint32_t read32(uint32_t addr);
    uint64_t read64(uint32_t addr);
    uint32_t read_code32(uint32_t addr);

    void write8(uint32_t addr, uint8_t value);
    void write16(uint32_t addr, uint16_t value);
    void write32(uint32_t addr, uint32_t value);
    void write64(uint32_t addr, uint64_t value);

    void trigger_decrypt();
    void check_mcu_timer();

    void set_p1_input(uint8_t p1_active_high_mask, bool start1 = false, bool coin1 = false);

    ArmAic& aic() { return aic_; }
    Pgm2MachineState& state() { return state_; }
    const RomSet& roms() const { return roms_; }

    void set_speedup_hook(SpeedupHook hook) { speedup_hook_ = std::move(hook); }
    void set_decrypt_hook(DecryptHook hook) { decrypt_hook_ = std::move(hook); }
    void set_code_write_hook(CodeWriteHook hook) { code_write_hook_ = std::move(hook); }
    void set_poll_write_hook(MainRamPollWriteHook hook) { poll_write_hook_ = std::move(hook); }

private:
    void mcu_command(bool is_command);
    void write_masked32(uint32_t addr, uint32_t data, uint32_t mask);
    uint32_t read_word_slow(uint32_t aligned_addr);

    inline bool in_itcm(uint32_t addr) const {
        return addr >= state_.tcm.cp15_itcm_base && addr <= state_.tcm.cp15_itcm_end;
    }
    inline bool in_dtcm(uint32_t addr) const {
        return addr >= state_.tcm.cp15_dtcm_base && addr <= state_.tcm.cp15_dtcm_end;
    }

    RomSet& roms_;
    Pgm2MachineState& state_;
    ArmAic aic_;

    SpeedupHook speedup_hook_;
    DecryptHook decrypt_hook_;
    CodeWriteHook code_write_hook_;
    MainRamPollWriteHook poll_write_hook_;
};

}  // namespace pgm2
