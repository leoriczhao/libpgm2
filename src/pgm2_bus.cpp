// license:BSD-3-Clause
// copyright-holders:David Haywood, Xing Xing, Andreas Naive, leoric
// PGM2 memory map, sprite key transform, and MCU HLE ported from MAME 0.264 src/mame/igs/pgm2.cpp

#include "pgm2_bus.hpp"

#include <bit>
#include <cstring>

namespace pgm2 {

namespace {

inline uint16_t load_u16_le(const uint8_t* p) {
    uint16_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

inline uint32_t load_u32_le(const uint8_t* p) {
    uint32_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

inline void store_u16_le(uint8_t* p, uint16_t v) {
    std::memcpy(p, &v, sizeof(v));
}

inline void store_u32_le(uint8_t* p, uint32_t v) {
    std::memcpy(p, &v, sizeof(v));
}

inline uint32_t read_array_u32(const uint8_t* base, std::size_t size, uint32_t off) {
    if (off + 4 <= size) {
        return load_u32_le(base + off);
    }
    uint32_t v = 0;
    for (uint32_t i = 0; i < 4; ++i) {
        if (off + i < size) {
            v |= static_cast<uint32_t>(base[off + i]) << (i * 8);
        }
    }
    return v;
}

inline void write_array_masked32(uint8_t* base, std::size_t size, uint32_t off, uint32_t data, uint32_t mask) {
    for (uint32_t i = 0; i < 4; ++i) {
        const uint32_t byte_mask = (mask >> (i * 8)) & 0xFFu;
        if (byte_mask != 0 && off + i < size) {
            const uint8_t b = static_cast<uint8_t>((data >> (i * 8)) & 0xFFu);
            base[off + i] = static_cast<uint8_t>((base[off + i] & ~byte_mask) | (b & byte_mask));
        }
    }
}

inline void combine_u32(uint32_t& reg, uint32_t data, uint32_t mask) {
    reg = (reg & ~mask) | (data & mask);
}

inline uint32_t bitrev32(uint32_t v) {
    v = ((v & 0x55555555u) << 1) | ((v >> 1) & 0x55555555u);
    v = ((v & 0x33333333u) << 2) | ((v >> 2) & 0x33333333u);
    v = ((v & 0x0F0F0F0Fu) << 4) | ((v >> 4) & 0x0F0F0F0Fu);
    v = ((v & 0x00FF00FFu) << 8) | ((v >> 8) & 0x00FF00FFu);
    return (v << 16) | (v >> 16);
}

}  // namespace

Pgm2Bus::Pgm2Bus(RomSet& roms, Pgm2MachineState& state)
    : roms_(roms), state_(state), aic_(state.aic) {}

void Pgm2Bus::reset() {
    state_.sram = roms_.default_sram;
    state_.mainram.fill(0);
    state_.sp_videoram.fill(0);
    state_.bg_videoram.fill(0);
    state_.fg_videoram.fill(0);
    state_.sp_palette.fill(0);
    state_.bg_palette.fill(0);
    state_.tx_palette.fill(0);
    state_.sp_zoom.fill(0);
    state_.lineram.fill(0);
    state_.shareram.fill(0);
    state_.bgscroll = 0;
    state_.fgscroll = 0;
    state_.vidmode = 0;
    state_.unk30120014 = 0;
    state_.share_bank = 0;
    state_.sprite_key = 0;
    state_.real_sprite_key = 0;
    state_.ymz774_cur_reg = 0;
    state_.mcu_regs.fill(0);
    state_.mcu_result0 = 0;
    state_.mcu_result1 = 0;
    state_.mcu_last_cmd = 0;
    state_.mcu_timer_active = false;
    state_.mcu_timer_target_cycle = 0;
    state_.encryption_table.fill(0);
    state_.has_decrypted = false;
    state_.inputs0 = 0xFFFFFFFFu;
    state_.inputs1 = 0xFFFFFFFFu;
    state_.elapsed_cycles = 0;
    aic_.reset();
}

void Pgm2Bus::set_p1_input(uint8_t p1_active_high_mask, bool start1, bool coin1) {
    state_.inputs0 = 0xFFFFFFFFu & ~static_cast<uint32_t>(p1_active_high_mask);
    uint32_t in1 = 0xFFFFFFFFu;
    if (start1) in1 &= ~0x00000400u;
    if (coin1) in1 &= ~0x00004000u;
    state_.inputs1 = in1;
}

void Pgm2Bus::trigger_decrypt() {
    ensure_rom_decrypted(roms_, state_.encryption_table.data());
    state_.has_decrypted = true;
    if (decrypt_hook_) {
        decrypt_hook_();
    }
}

void Pgm2Bus::check_mcu_timer() {
    if (state_.mcu_timer_active && state_.elapsed_cycles >= state_.mcu_timer_target_cycle) {
        state_.mcu_timer_active = false;
        aic_.set_irq(3, true);
    }
}

// Standalone port of MAME 0.264 pgm2_state::mcu_command (no IC card attached).
void Pgm2Bus::mcu_command(bool is_command) {
    const uint8_t cmd = static_cast<uint8_t>(state_.mcu_regs[0] & 0xFFu);
    if (is_command) {
        state_.mcu_last_cmd = cmd;
        uint8_t status = 0xF7u;  // command accepted
        uint64_t delay_cycles = kCpuClockHz / 1000ULL;  // 1 ms

        switch (cmd) {
            case 0xF6u:  // get result
                state_.mcu_regs[3] = state_.mcu_result0;
                state_.mcu_regs[4] = state_.mcu_result1;
                state_.mcu_last_cmd = 0;
                break;
            case 0xE0u:  // command port test
                state_.mcu_result0 = state_.mcu_regs[0];
                state_.mcu_result1 = state_.mcu_regs[1];
                break;
            case 0xE1u: {  // shared RAM access
                const uint8_t mode = static_cast<uint8_t>((state_.mcu_regs[0] >> 16) & 0xFFu);
                const uint8_t data = static_cast<uint8_t>((state_.mcu_regs[0] >> 24) & 0xFFu);
                if (mode == 2u) {
                    const uint32_t bank_off = ((~state_.share_bank) & 1u) * 128u;
                    std::memset(state_.shareram.data() + bank_off, data, 128);
                }
                state_.mcu_result0 = cmd;
                state_.mcu_result1 = 0;
                break;
            }
            case 0xC0u:
            case 0xC1u:
            case 0xC2u:
            case 0xC3u:
            case 0xC4u:
            case 0xC5u:
            case 0xC6u:
            case 0xC7u:
            case 0xC8u:
            case 0xC9u:
                // White card / no card inserted: matches MAME present() == -1
                status = 0xF4u;
                state_.mcu_result0 = cmd;
                break;
            default:
                status = 0xF4u;
                break;
        }
        state_.mcu_regs[3] = (state_.mcu_regs[3] & 0xFF00FFFFu) | (static_cast<uint32_t>(status) << 16);
        state_.mcu_timer_active = true;
        state_.mcu_timer_target_cycle = state_.elapsed_cycles + delay_cycles;
    } else if (state_.mcu_last_cmd != 0u) {
        state_.mcu_regs[3] = (state_.mcu_regs[3] & 0xFF00FFFFu) | 0x00F20000u;
        state_.mcu_timer_active = true;
        state_.mcu_timer_target_cycle = state_.elapsed_cycles + (kCpuClockHz / 10000ULL);  // 100 us
        state_.mcu_last_cmd = 0;
    }
}

uint32_t Pgm2Bus::read_word_slow(uint32_t addr) {
    // 0x00000000..0x00003FFF: 16 KB internal ROM
    if (addr < kInternalRomSize) {
        return read_array_u32(roms_.internal_rom.data(), roms_.internal_rom.size(), addr);
    }
    // 0x02000000..0x0200FFFF: 64 KB SRAM
    if (addr >= 0x02000000u && addr <= 0x0200FFFFu) {
        return read_array_u32(state_.sram.data(), state_.sram.size(), addr - 0x02000000u);
    }
    // 0x03600000..0x036BFFFF: MCU registers
    if (addr >= 0x03600000u && addr <= 0x036BFFFCu) {
        const uint32_t reg = ((addr - 0x03600000u) >> 17) & 7u;
        return state_.mcu_regs[reg];
    }
    // 0x03900000..0x03900003 / 0x03A00000..0x03A00003: Input ports
    if (addr == 0x03900000u) {
        return state_.inputs0;
    }
    if (addr == 0x03A00000u) {
        return state_.inputs1;
    }
    // 0x10000000..0x10FFFFFF: 16 MB external main ROM
    if (addr >= 0x10000000u && addr <= 0x10FFFFFFu) {
        const auto& src = state_.has_decrypted ? roms_.mainrom_decrypted : roms_.mainrom_encrypted;
        return read_array_u32(src.data(), src.size(), addr - 0x10000000u);
    }
    // 0x20000000..0x2007FFFF: 512 KB main RAM
    if (addr >= 0x20000000u && addr <= 0x2007FFFFu) {
        if (addr == 0x20020114u && speedup_hook_) {
            speedup_hook_();
        }
        return read_array_u32(state_.mainram.data(), state_.mainram.size(), addr - 0x20000000u);
    }
    // 0x30000000..0x3012FFFF: VRAM & video registers
    if (addr >= 0x30000000u && addr <= 0x3012FFFFu) {
        if (addr <= 0x30001FFFu) {
            return read_array_u32(state_.sp_videoram.data(), state_.sp_videoram.size(), addr - 0x30000000u);
        }
        if (addr >= 0x30020000u && addr <= 0x30021FFFu) {
            return read_array_u32(state_.bg_videoram.data(), state_.bg_videoram.size(), addr - 0x30020000u);
        }
        if (addr >= 0x30040000u && addr <= 0x30045FFFu) {
            return read_array_u32(state_.fg_videoram.data(), state_.fg_videoram.size(), addr - 0x30040000u);
        }
        if (addr >= 0x30060000u && addr <= 0x30063FFFu) {
            return read_array_u32(state_.sp_palette.data(), state_.sp_palette.size(), addr - 0x30060000u);
        }
        if (addr >= 0x30080000u && addr <= 0x30081FFFu) {
            return read_array_u32(state_.bg_palette.data(), state_.bg_palette.size(), addr - 0x30080000u);
        }
        if (addr >= 0x300A0000u && addr <= 0x300A07FFu) {
            return read_array_u32(state_.tx_palette.data(), state_.tx_palette.size(), addr - 0x300A0000u);
        }
        if (addr >= 0x300C0000u && addr <= 0x300C01FFu) {
            return read_array_u32(state_.sp_zoom.data(), state_.sp_zoom.size(), addr - 0x300C0000u);
        }
        if (addr >= 0x300E0000u && addr <= 0x300EFFFFu) {
            return read_array_u32(state_.lineram.data(), state_.lineram.size(), (addr - 0x300E0000u) & 0x3FFu);
        }
        if (addr >= 0x30100000u && addr <= 0x301000FFu) {
            const uint32_t bank_off = (state_.share_bank & 1u) * 128u;
            const uint32_t idx0 = (addr - 0x30100000u) >> 1;
            const uint32_t b0 = state_.shareram[bank_off + (idx0 & 0x7Fu)];
            const uint32_t b2 = state_.shareram[bank_off + ((idx0 + 1u) & 0x7Fu)];
            return b0 | (b2 << 16);
        }
        switch (addr) {
            case 0x30120000u: return state_.bgscroll;
            case 0x30120008u: return state_.fgscroll;
            case 0x3012000Cu: return state_.vidmode;
            default:          return 0;
        }
    }
    // 0x40000000..0x40000003: YMZ774 (silent; 0xe3/0xe4 playing masks return 0)
    if (addr == 0x40000000u) {
        return 0;
    }
    // 0xFFFFF000..0xFFFFF14B: Atmel ARM AIC
    if (addr >= 0xFFFFF000u && addr <= 0xFFFFF14Bu) {
        return aic_.read32(addr - 0xFFFFF000u);
    }
    // 0xFFFFFA0C..0xFFFFFA0F: unk_startup_r
    if (addr == 0xFFFFFA0Cu) {
        return 0x00000180u;
    }
    // 0xFFFFFC00..0xFFFFFCFF: encryption_table
    if (addr >= 0xFFFFFC00u && addr <= 0xFFFFFCFFu) {
        return read_array_u32(state_.encryption_table.data(), state_.encryption_table.size(), addr - 0xFFFFFC00u);
    }
    // 0xFFFFFD28..0xFFFFFD2B: RTTC elapsed seconds
    if (addr == 0xFFFFFD28u) {
        return static_cast<uint32_t>(state_.elapsed_cycles / kCpuClockHz);
    }
    return 0;
}

void Pgm2Bus::write_masked32(uint32_t addr, uint32_t data, uint32_t mask) {
    // 0x02000000..0x0200FFFF: 64 KB SRAM
    if (addr >= 0x02000000u && addr <= 0x0200FFFFu) {
        write_array_masked32(state_.sram.data(), state_.sram.size(), addr - 0x02000000u, data, mask);
        return;
    }
    // 0x03600000..0x036BFFFF: MCU registers
    if (addr >= 0x03600000u && addr <= 0x036BFFFCu) {
        const uint32_t reg = ((addr - 0x03600000u) >> 17) & 7u;
        combine_u32(state_.mcu_regs[reg], data, mask);
        if (reg == 2u && state_.mcu_regs[2] != 0u) {
            mcu_command(true);
        }
        if (reg == 5u && state_.mcu_regs[5] != 0u) {
            mcu_command(false);
            aic_.set_irq(3, false);
        }
        return;
    }
    // 0x20000000..0x2007FFFF: 512 KB main RAM
    if (addr >= 0x20000000u && addr <= 0x2007FFFFu) {
        write_array_masked32(state_.mainram.data(), state_.mainram.size(), addr - 0x20000000u, data, mask);
        if ((addr == 0x20020114u || addr == 0x20020118u) && poll_write_hook_) {
            poll_write_hook_();
        }
        if (code_write_hook_) {
            code_write_hook_(addr, 4u);
        }
        return;
    }
    // 0x30000000..0x3012FFFF: VRAM & video registers
    if (addr >= 0x30000000u && addr <= 0x3012FFFFu) {
        if (addr <= 0x30001FFFu) {
            write_array_masked32(state_.sp_videoram.data(), state_.sp_videoram.size(), addr - 0x30000000u, data, mask);
            return;
        }
        if (addr >= 0x30020000u && addr <= 0x30021FFFu) {
            write_array_masked32(state_.bg_videoram.data(), state_.bg_videoram.size(), addr - 0x30020000u, data, mask);
            return;
        }
        if (addr >= 0x30040000u && addr <= 0x30045FFFu) {
            write_array_masked32(state_.fg_videoram.data(), state_.fg_videoram.size(), addr - 0x30040000u, data, mask);
            return;
        }
        if (addr >= 0x30060000u && addr <= 0x30063FFFu) {
            write_array_masked32(state_.sp_palette.data(), state_.sp_palette.size(), addr - 0x30060000u, data, mask);
            return;
        }
        if (addr >= 0x30080000u && addr <= 0x30081FFFu) {
            write_array_masked32(state_.bg_palette.data(), state_.bg_palette.size(), addr - 0x30080000u, data, mask);
            return;
        }
        if (addr >= 0x300A0000u && addr <= 0x300A07FFu) {
            write_array_masked32(state_.tx_palette.data(), state_.tx_palette.size(), addr - 0x300A0000u, data, mask);
            return;
        }
        if (addr >= 0x300C0000u && addr <= 0x300C01FFu) {
            write_array_masked32(state_.sp_zoom.data(), state_.sp_zoom.size(), addr - 0x300C0000u, data, mask);
            return;
        }
        if (addr >= 0x300E0000u && addr <= 0x300EFFFFu) {
            write_array_masked32(state_.lineram.data(), state_.lineram.size(), (addr - 0x300E0000u) & 0x3FFu, data, mask);
            return;
        }
        if (addr >= 0x30100000u && addr <= 0x301000FFu) {
            const uint32_t bank_off = (state_.share_bank & 1u) * 128u;
            const uint32_t idx0 = (addr - 0x30100000u) >> 1;
            if (mask & 0x000000FFu) {
                state_.shareram[bank_off + (idx0 & 0x7Fu)] = static_cast<uint8_t>(data & 0xFFu);
            }
            if (mask & 0x00FF0000u) {
                state_.shareram[bank_off + ((idx0 + 1u) & 0x7Fu)] = static_cast<uint8_t>((data >> 16) & 0xFFu);
            }
            return;
        }
        switch (addr) {
            case 0x30120000u: combine_u32(state_.bgscroll, data, mask); break;
            case 0x30120008u: combine_u32(state_.fgscroll, data, mask); break;
            case 0x3012000Cu: combine_u32(state_.vidmode, data, mask); break;
            case 0x30120014u: combine_u32(state_.unk30120014, data, mask); break;
            case 0x30120018u:
                if (mask & 0x0000FFFFu) {
                    aic_.set_irq(12, false);
                }
                break;
            case 0x30120030u:
                if (mask & 0xFFFF0000u) {
                    const uint16_t m16 = static_cast<uint16_t>(mask >> 16);
                    const uint16_t d16 = static_cast<uint16_t>(data >> 16);
                    state_.share_bank = static_cast<uint16_t>((state_.share_bank & ~m16) | (d16 & m16));
                }
                break;
            case 0x30120038u:
                combine_u32(state_.sprite_key, data, mask);
                state_.real_sprite_key = bitrev32(state_.sprite_key ^ 0x90055555u);
                break;
            default: break;
        }
        return;
    }
    // 0x40000000..0x40000003: YMZ774 register latch (even byte offsets)
    if (addr == 0x40000000u) {
        if (mask & 0x000000FFu) {
            state_.ymz774_cur_reg = static_cast<uint8_t>(data & 0xFFu);
        }
        return;
    }
    // 0xFFFFF000..0xFFFFF14B: Atmel ARM AIC
    if (addr >= 0xFFFFF000u && addr <= 0xFFFFF14Bu) {
        aic_.write32(addr - 0xFFFFF000u, data, mask);
        return;
    }
    // 0xFFFFF430..0xFFFFF437: PIO nop write
    if (addr >= 0xFFFFF430u && addr <= 0xFFFFF437u) {
        return;
    }
    // 0xFFFFFA08..0xFFFFFA0B: encryption_do_w
    if (addr == 0xFFFFFA08u) {
        trigger_decrypt();
        return;
    }
    // 0xFFFFFC00..0xFFFFFCFF: encryption_table
    if (addr >= 0xFFFFFC00u && addr <= 0xFFFFFCFFu) {
        write_array_masked32(state_.encryption_table.data(), state_.encryption_table.size(), addr - 0xFFFFFC00u, data, mask);
        return;
    }
}

uint32_t Pgm2Bus::read_code32(uint32_t addr) {
    addr &= ~3u;
    if (in_itcm(addr)) {
        return load_u32_le(state_.tcm.itcm.data() + (addr & 0x7FFFu));
    }
    if (in_dtcm(addr)) {
        return load_u32_le(state_.tcm.dtcm.data() + (addr & 0x3FFFu));
    }
    if (addr >= 0x10000000u && addr <= 0x10FFFFFCu) {
        const auto& src = state_.has_decrypted ? roms_.mainrom_decrypted : roms_.mainrom_encrypted;
        return load_u32_le(src.data() + (addr - 0x10000000u));
    }
    if (addr < kInternalRomSize) {
        return load_u32_le(roms_.internal_rom.data() + addr);
    }
    if (addr >= 0x20000000u && addr <= 0x2007FFFCu) {
        return load_u32_le(state_.mainram.data() + (addr - 0x20000000u));
    }
    return read_word_slow(addr);
}

uint8_t Pgm2Bus::read8(uint32_t addr) {
    if (in_itcm(addr)) {
        return state_.tcm.itcm[addr & 0x7FFFu];
    }
    if (in_dtcm(addr)) {
        return state_.tcm.dtcm[addr & 0x3FFFu];
    }
    if (addr >= 0x20000000u && addr <= 0x2007FFFFu) {
        return state_.mainram[addr - 0x20000000u];
    }
    if (addr >= 0x10000000u && addr <= 0x10FFFFFFu) {
        const auto& src = state_.has_decrypted ? roms_.mainrom_decrypted : roms_.mainrom_encrypted;
        return src[addr - 0x10000000u];
    }
    if (addr >= 0xFFFFFC00u && addr <= 0xFFFFFCFFu) {
        return state_.encryption_table[addr - 0xFFFFFC00u];
    }
    const uint32_t word = read_word_slow(addr & ~3u);
    return static_cast<uint8_t>((word >> ((addr & 3u) * 8u)) & 0xFFu);
}

uint16_t Pgm2Bus::read16(uint32_t addr) {
    addr &= ~1u;
    if (in_itcm(addr)) {
        return load_u16_le(state_.tcm.itcm.data() + (addr & 0x7FFEu));
    }
    if (in_dtcm(addr)) {
        return load_u16_le(state_.tcm.dtcm.data() + (addr & 0x3FFEu));
    }
    if (addr >= 0x20000000u && addr <= 0x2007FFFEu) {
        return load_u16_le(state_.mainram.data() + (addr - 0x20000000u));
    }
    if (addr >= 0x10000000u && addr <= 0x10FFFFFEu) {
        const auto& src = state_.has_decrypted ? roms_.mainrom_decrypted : roms_.mainrom_encrypted;
        return load_u16_le(src.data() + (addr - 0x10000000u));
    }
    const uint32_t word = read_word_slow(addr & ~3u);
    return static_cast<uint16_t>((word >> ((addr & 3u) * 8u)) & 0xFFFFu);
}

uint32_t Pgm2Bus::read32(uint32_t addr) {
    const uint32_t rot = (addr & 3u) * 8u;
    const uint32_t aligned = addr & ~3u;
    uint32_t result = 0;

    if (in_itcm(addr)) {
        result = load_u32_le(state_.tcm.itcm.data() + (aligned & 0x7FFFu));
    } else if (in_dtcm(addr)) {
        result = load_u32_le(state_.tcm.dtcm.data() + (aligned & 0x3FFFu));
    } else if (aligned >= 0x20000000u && aligned <= 0x2007FFFCu) {
        if (aligned == 0x20020114u && speedup_hook_) {
            speedup_hook_();
        }
        result = load_u32_le(state_.mainram.data() + (aligned - 0x20000000u));
    } else if (aligned >= 0x10000000u && aligned <= 0x10FFFFFCu) {
        const auto& src = state_.has_decrypted ? roms_.mainrom_decrypted : roms_.mainrom_encrypted;
        result = load_u32_le(src.data() + (aligned - 0x10000000u));
    } else {
        result = read_word_slow(aligned);
    }

    return rot != 0u ? std::rotr(result, rot) : result;
}

uint64_t Pgm2Bus::read64(uint32_t addr) {
    const uint32_t lo = read32(addr & ~3u);
    const uint32_t hi = read32((addr & ~3u) + 4u);
    return static_cast<uint64_t>(lo) | (static_cast<uint64_t>(hi) << 32);
}

void Pgm2Bus::write8(uint32_t addr, uint8_t value) {
    if (in_itcm(addr)) {
        state_.tcm.itcm[addr & 0x7FFFu] = value;
        if (code_write_hook_) code_write_hook_(addr, 1u);
        return;
    }
    if (in_dtcm(addr)) {
        state_.tcm.dtcm[addr & 0x3FFFu] = value;
        return;
    }
    if (addr >= 0x20000000u && addr <= 0x2007FFFFu) {
        state_.mainram[addr - 0x20000000u] = value;
        if (((addr & ~3u) == 0x20020114u || (addr & ~3u) == 0x20020118u) && poll_write_hook_) {
            poll_write_hook_();
        }
        if (code_write_hook_) code_write_hook_(addr, 1u);
        return;
    }
    if (addr >= 0xFFFFFC00u && addr <= 0xFFFFFCFFu) {
        state_.encryption_table[addr - 0xFFFFFC00u] = value;
        return;
    }
    const uint32_t shift = (addr & 3u) * 8u;
    write_masked32(addr & ~3u, static_cast<uint32_t>(value) << shift, 0xFFu << shift);
}

void Pgm2Bus::write16(uint32_t addr, uint16_t value) {
    addr &= ~1u;
    if (in_itcm(addr)) {
        store_u16_le(state_.tcm.itcm.data() + (addr & 0x7FFEu), value);
        if (code_write_hook_) code_write_hook_(addr, 2u);
        return;
    }
    if (in_dtcm(addr)) {
        store_u16_le(state_.tcm.dtcm.data() + (addr & 0x3FFEu), value);
        return;
    }
    if (addr >= 0x20000000u && addr <= 0x2007FFFEu) {
        store_u16_le(state_.mainram.data() + (addr - 0x20000000u), value);
        if (((addr & ~3u) == 0x20020114u || (addr & ~3u) == 0x20020118u) && poll_write_hook_) {
            poll_write_hook_();
        }
        if (code_write_hook_) code_write_hook_(addr, 2u);
        return;
    }
    const uint32_t shift = (addr & 3u) * 8u;
    write_masked32(addr & ~3u, static_cast<uint32_t>(value) << shift, 0xFFFFu << shift);
}

void Pgm2Bus::write32(uint32_t addr, uint32_t value) {
    addr &= ~3u;
    if (in_itcm(addr)) {
        store_u32_le(state_.tcm.itcm.data() + (addr & 0x7FFFu), value);
        if (code_write_hook_) code_write_hook_(addr, 4u);
        return;
    }
    if (in_dtcm(addr)) {
        store_u32_le(state_.tcm.dtcm.data() + (addr & 0x3FFFu), value);
        return;
    }
    if (addr >= 0x20000000u && addr <= 0x2007FFFCu) {
        store_u32_le(state_.mainram.data() + (addr - 0x20000000u), value);
        if ((addr == 0x20020114u || addr == 0x20020118u) && poll_write_hook_) {
            poll_write_hook_();
        }
        if (code_write_hook_) code_write_hook_(addr, 4u);
        return;
    }
    write_masked32(addr, value, 0xFFFFFFFFu);
}

void Pgm2Bus::write64(uint32_t addr, uint64_t value) {
    addr &= ~3u;
    write32(addr, static_cast<uint32_t>(value & 0xFFFFFFFFu));
    write32(addr + 4u, static_cast<uint32_t>(value >> 32));
}

}  // namespace pgm2
