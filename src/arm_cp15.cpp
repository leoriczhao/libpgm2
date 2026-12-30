// license:BSD-3-Clause
// copyright-holders:Steve Ellenoff, R. Belmont, Ryan Holtz, leoric
// Standalone port of MAME 0.264 arm946es CP15/TCM behavior (src/devices/cpu/arm7/arm7.cpp:1929-2067)
#include "arm_cp15.hpp"

namespace pgm2 {

Arm946CP15::Arm946CP15(Arm946TcmState& state) : s_(state) {}

void Arm946CP15::reset() {
    s_.itcm.fill(0);
    s_.dtcm.fill(0);
    s_.cp15_control = 0x78u;
    s_.cp15_itcm_reg = 0;
    s_.cp15_dtcm_reg = 0;
    refresh_tcm();
}

void Arm946CP15::refresh_dtcm() {
    if ((s_.cp15_control & (1u << 16)) != 0u) {
        s_.cp15_dtcm_base = s_.cp15_dtcm_reg & ~0xFFFu;
        s_.cp15_dtcm_size = 512u << ((s_.cp15_dtcm_reg & 0x3Fu) >> 1);
        s_.cp15_dtcm_end = s_.cp15_dtcm_base + s_.cp15_dtcm_size;
    } else {
        s_.cp15_dtcm_base = 0xFFFFFFFFu;
        s_.cp15_dtcm_size = 0;
        s_.cp15_dtcm_end = 0;
    }
}

void Arm946CP15::refresh_itcm() {
    if ((s_.cp15_control & (1u << 18)) != 0u) {
        s_.cp15_itcm_base = 0u;
        s_.cp15_itcm_size = 512u << ((s_.cp15_itcm_reg & 0x3Fu) >> 1);
        s_.cp15_itcm_end = s_.cp15_itcm_base + s_.cp15_itcm_size;
    } else {
        s_.cp15_itcm_base = 0xFFFFFFFFu;
        s_.cp15_itcm_size = 0;
        s_.cp15_itcm_end = 0;
    }
}

void Arm946CP15::refresh_tcm() {
    refresh_dtcm();
    refresh_itcm();
}

std::uint64_t Arm946CP15::write_control_cb(void* arg, std::uint32_t value, std::uint32_t) {
    auto* self = static_cast<Arm946CP15*>(arg);
    const uint32_t prev_itcm = self->s_.cp15_itcm_base;
    const uint32_t prev_itcm_end = self->s_.cp15_itcm_end;
    self->s_.cp15_control = value;
    self->refresh_dtcm();
    self->refresh_itcm();
    if ((prev_itcm != self->s_.cp15_itcm_base || prev_itcm_end != self->s_.cp15_itcm_end) &&
        self->invalidate_cb_) {
        self->invalidate_cb_();
    }
    return 0;
}

std::uint64_t Arm946CP15::write_dtcm_cb(void* arg, std::uint32_t value, std::uint32_t) {
    auto* self = static_cast<Arm946CP15*>(arg);
    self->s_.cp15_dtcm_reg = value;
    self->refresh_dtcm();
    return 0;
}

std::uint64_t Arm946CP15::write_itcm_cb(void* arg, std::uint32_t value, std::uint32_t) {
    auto* self = static_cast<Arm946CP15*>(arg);
    self->s_.cp15_itcm_reg = value;
    self->refresh_itcm();
    if (self->invalidate_cb_) {
        self->invalidate_cb_();
    }
    return 0;
}

std::uint64_t Arm946CP15::write_cache_cb(void* arg, std::uint32_t, std::uint32_t) {
    auto* self = static_cast<Arm946CP15*>(arg);
    if (self->invalidate_cb_) {
        self->invalidate_cb_();
    }
    return 0;
}

std::uint64_t Arm946CP15::write_noop_cb(void*, std::uint32_t, std::uint32_t) {
    return 0;
}

std::uint64_t Arm946CP15::read_zero_cb(void*, std::uint32_t, std::uint32_t) {
    return 0;
}

std::optional<Dynarmic::A32::Coprocessor::Callback> Arm946CP15::CompileInternalOperation(
    bool, unsigned,
    Dynarmic::A32::CoprocReg,
    Dynarmic::A32::CoprocReg,
    Dynarmic::A32::CoprocReg,
    unsigned
) {
    return std::nullopt;
}

Dynarmic::A32::Coprocessor::CallbackOrAccessOneWord Arm946CP15::CompileSendOneWord(
    bool, unsigned,
    Dynarmic::A32::CoprocReg CRn,
    Dynarmic::A32::CoprocReg CRm,
    unsigned opc2
) {
    using Dynarmic::A32::CoprocReg;
    switch (CRn) {
        case CoprocReg::C1:
            return Callback{&Arm946CP15::write_control_cb, this};
        case CoprocReg::C7:
            // Cache maintenance (invalidate I-cache / drain write buffer)
            if (CRm == CoprocReg::C5 || CRm == CoprocReg::C7) {
                return Callback{&Arm946CP15::write_cache_cb, this};
            }
            return Callback{&Arm946CP15::write_noop_cb, nullptr};
        case CoprocReg::C9:
            if (CRm == CoprocReg::C1) {
                if (opc2 == 0) {
                    return Callback{&Arm946CP15::write_dtcm_cb, this};
                }
                if (opc2 == 1) {
                    return Callback{&Arm946CP15::write_itcm_cb, this};
                }
            }
            return Callback{&Arm946CP15::write_noop_cb, nullptr};
        case CoprocReg::C2:
        case CoprocReg::C3:
        case CoprocReg::C5:
        case CoprocReg::C6:
        default:
            return Callback{&Arm946CP15::write_noop_cb, nullptr};
    }
}

Dynarmic::A32::Coprocessor::CallbackOrAccessTwoWords Arm946CP15::CompileSendTwoWords(
    bool, unsigned, Dynarmic::A32::CoprocReg
) {
    return std::monostate{};
}

Dynarmic::A32::Coprocessor::CallbackOrAccessOneWord Arm946CP15::CompileGetOneWord(
    bool, unsigned,
    Dynarmic::A32::CoprocReg CRn,
    Dynarmic::A32::CoprocReg CRm,
    unsigned opc2
) {
    using Dynarmic::A32::CoprocReg;
    switch (CRn) {
        case CoprocReg::C0:
            if (opc2 == 0) return &chip_id_;
            if (opc2 == 1) return &cache_id_;
            if (opc2 == 2) return &tcm_size_;
            return Callback{&Arm946CP15::read_zero_cb, nullptr};
        case CoprocReg::C1:
            return &s_.cp15_control;
        case CoprocReg::C9:
            if (CRm == CoprocReg::C1) {
                if (opc2 == 0) return &s_.cp15_dtcm_reg;
                if (opc2 == 1) return &s_.cp15_itcm_reg;
            }
            return Callback{&Arm946CP15::read_zero_cb, nullptr};
        default:
            return Callback{&Arm946CP15::read_zero_cb, nullptr};
    }
}

Dynarmic::A32::Coprocessor::CallbackOrAccessTwoWords Arm946CP15::CompileGetTwoWords(
    bool, unsigned, Dynarmic::A32::CoprocReg
) {
    return std::monostate{};
}

std::optional<Dynarmic::A32::Coprocessor::Callback> Arm946CP15::CompileLoadWords(
    bool, bool, Dynarmic::A32::CoprocReg, std::optional<std::uint8_t>
) {
    return std::nullopt;
}

std::optional<Dynarmic::A32::Coprocessor::Callback> Arm946CP15::CompileStoreWords(
    bool, bool, Dynarmic::A32::CoprocReg, std::optional<std::uint8_t>
) {
    return std::nullopt;
}

}  // namespace pgm2
