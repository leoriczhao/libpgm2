// license:BSD-3-Clause
// copyright-holders:leoric
#pragma once

#include <cstdint>

namespace pgm2 {

// Sentinel SVC immediates emitted by PreCodeReadHook.
constexpr uint32_t kPrivTrapSvc = 0x00FF0001u;
constexpr uint32_t kSpeedupTrapSvc = 0x00FF0002u;

// Returns true for 32-bit ARM instructions that Dynarmic's user-mode A32 core cannot emulate
// faithfully on its own (privileged CPSR control / SPSR accesses, exception-return ALU writes to PC,
// and user-bank LDM^/STM^). Ordinary BX/BLX and NZCVQ-only MSR CPSR_f stay natively JIT-compiled.
constexpr inline bool is_privileged_arm_insn(uint32_t w) {
    // 0xFxxxxxxx is unconditional ARMv5+ extension space (BLX imm, PLD, etc.), never MSR/MRS/DP/LDM^.
    if ((w >> 28) == 0xFu) {
        return false;
    }

    // Exclude BX Rm (0x012fff1x) and BLX Rm (0x012fff3x), which overlap MSR reg encoding bits.
    if ((w & 0x0FFFFFF0u) == 0x012FFF10u || (w & 0x0FFFFFF0u) == 0x012FFF30u) {
        return false;
    }

    // MSR (register): bits 27:23=00010, bit21:20=10, bits 15:12=1111, bits 7:4=0000.
    // Privileged when R (bit 22, SPSR) is set or mask bit 16 (control byte c) is written.
    if ((w & 0x0FB0FFF0u) == 0x0120F000u) {
        const bool is_spsr = ((w >> 22) & 1u) != 0u;
        const bool writes_c = ((w >> 16) & 1u) != 0u;
        return is_spsr || writes_c;
    }

    // MSR (immediate): bits 27:23=00110, bit21:20=10, bits 15:12=1111.
    if ((w & 0x0FB0F000u) == 0x0320F000u) {
        const bool is_spsr = ((w >> 22) & 1u) != 0u;
        const bool writes_c = ((w >> 16) & 1u) != 0u;
        return is_spsr || writes_c;
    }

    // MRS SPSR, Rd (bit 22 == 1). Reading CPSR (bit 22 == 0) is handled by Dynarmic.
    if ((w & 0x0FFF0FFFu) == 0x014F0000u) {
        return true;
    }

    // LDM^ / STM^ (bits 27:25 == 100, S bit 22 == 1).
    if ((w & 0x0E400000u) == 0x08400000u) {
        return true;
    }

    // Data-processing with S=1 and Rd=PC (e.g., SUBS PC, LR, #4; MOVS PC, LR), excluding TST/TEQ/CMP/CMN.
    if ((w & 0x0C10F000u) == 0x0010F000u) {
        const bool is_imm = ((w >> 25) & 1u) != 0u;
        const bool is_ext = !is_imm && ((w & 0x00000090u) == 0x00000090u);
        const uint32_t opcode = (w >> 21) & 0xFu;
        if (!is_ext && (opcode < 8u || opcode > 11u)) {
            return true;
        }
    }

    return false;
}

}  // namespace pgm2
