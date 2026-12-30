// license:BSD-3-Clause
// copyright-holders:David Haywood, MetalliC
// Standalone port from MAME 0.264 src/devices/machine/atmel_arm_aic.cpp

#include "arm_aic.hpp"

#include <bit>

namespace pgm2 {

void ArmAic::reset() {
    s_.irqs_enabled = 0;
    s_.irqs_pending = 0;
    s_.current_irq_vector = 0;
    s_.current_firq_vector = 0;
    s_.status = 0;
    s_.core_status = 0;
    s_.spurious_vector = 0;
    s_.debug = 0;
    s_.fast_irqs = 1;
    s_.lvlidx = 0;
    s_.aic_smr.fill(0);
    s_.aic_svr.fill(0);
    s_.level_stack.fill(0);
    s_.level_stack[0] = -1;
}

void ArmAic::set_lines() {
    if (irq_out_) {
        irq_out_(irq_line_asserted());
    }
}

void ArmAic::check_irqs() {
    s_.core_status = 0;

    uint32_t mask = s_.irqs_enabled & s_.irqs_pending & ~s_.fast_irqs;
    if (mask != 0) {
        const int pri = get_level();
        do {
            const uint8_t idx = static_cast<uint8_t>(31 - std::countl_zero(mask));
            if (static_cast<int>(s_.aic_smr[idx] & 7u) > pri) {
                s_.core_status |= 2u;
                break;
            }
            mask ^= (1u << idx);
        } while (mask != 0);
    }

    if ((s_.irqs_enabled & s_.irqs_pending & s_.fast_irqs) != 0) {
        s_.core_status |= 1u;
    }

    set_lines();
}

void ArmAic::set_irq(int line, bool asserted) {
    if (line < 0 || line >= 32) {
        return;
    }
    if (asserted) {
        s_.irqs_pending |= (1u << line);
    } else if (s_.aic_smr[line] & 0x40u) {
        s_.irqs_pending &= ~(1u << line);
    }
    check_irqs();
}

uint32_t ArmAic::irq_vector_r() {
    uint32_t mask = s_.irqs_enabled & s_.irqs_pending & ~s_.fast_irqs;
    s_.current_irq_vector = s_.spurious_vector;
    if (mask != 0) {
        int pri = get_level();
        int midx = -1;
        do {
            const uint8_t idx = static_cast<uint8_t>(31 - std::countl_zero(mask));
            if (static_cast<int>(s_.aic_smr[idx] & 7u) >= pri) {
                midx = idx;
                pri = static_cast<int>(s_.aic_smr[idx] & 7u);
            }
            mask ^= (1u << idx);
        } while (mask != 0);

        if (midx > 0) {
            s_.status = static_cast<uint32_t>(midx);
            s_.current_irq_vector = s_.aic_svr[midx];
            push_level(static_cast<int>(s_.aic_smr[midx] & 7u));
            if (s_.aic_smr[midx] & 0x20u) {
                s_.irqs_pending ^= (1u << midx);
            }
        }
    }

    s_.core_status &= ~2u;
    set_lines();
    return s_.current_irq_vector;
}

uint32_t ArmAic::firq_vector_r() {
    s_.current_firq_vector =
        ((s_.irqs_enabled & s_.irqs_pending & s_.fast_irqs) != 0) ? s_.aic_svr[0] : s_.spurious_vector;
    return s_.current_firq_vector;
}

uint32_t ArmAic::read32(uint32_t offset) {
    if (offset < 0x080u) {
        return s_.aic_smr[offset >> 2];
    }
    if (offset < 0x100u) {
        return s_.aic_svr[(offset - 0x080u) >> 2];
    }
    switch (offset) {
        case 0x100u: return irq_vector_r();
        case 0x104u: return firq_vector_r();
        case 0x108u: return s_.status;
        case 0x10cu: return s_.irqs_pending;
        case 0x110u: return s_.irqs_enabled;
        case 0x114u: return s_.core_status;
        case 0x148u: return s_.fast_irqs;
        default:     return 0;
    }
}

void ArmAic::write32(uint32_t offset, uint32_t data, uint32_t mask) {
    if (offset < 0x080u) {
        uint32_t& reg = s_.aic_smr[offset >> 2];
        reg = (reg & ~mask) | (data & mask);
        return;
    }
    if (offset < 0x100u) {
        uint32_t& reg = s_.aic_svr[(offset - 0x080u) >> 2];
        reg = (reg & ~mask) | (data & mask);
        return;
    }
    switch (offset) {
        case 0x120u:
            s_.irqs_enabled |= (data & mask);
            check_irqs();
            break;
        case 0x124u:
            s_.irqs_enabled &= ~(data & mask);
            check_irqs();
            break;
        case 0x128u:
            s_.irqs_pending &= ~(data & mask);
            check_irqs();
            break;
        case 0x12cu:
            s_.irqs_pending |= (data & mask);
            check_irqs();
            break;
        case 0x130u:
            s_.status = 0;
            pop_level();
            check_irqs();
            break;
        case 0x134u:
            s_.spurious_vector = (s_.spurious_vector & ~mask) | (data & mask);
            break;
        case 0x138u:
            s_.debug = (s_.debug & ~mask) | (data & mask);
            check_irqs();
            break;
        case 0x140u:
            s_.fast_irqs |= (data & mask);
            check_irqs();
            break;
        case 0x144u:
            s_.fast_irqs &= ~(data & mask) | 1u;
            check_irqs();
            break;
        default:
            break;
    }
}

}  // namespace pgm2
