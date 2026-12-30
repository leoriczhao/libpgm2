// license:BSD-3-Clause
// copyright-holders:David Haywood, MetalliC
// Standalone port from MAME 0.264 src/devices/machine/atmel_arm_aic.h
#pragma once

#include <array>
#include <cstdint>
#include <functional>

namespace pgm2 {

struct ArmAicState {
    uint32_t irqs_enabled = 0;
    uint32_t irqs_pending = 0;
    uint32_t current_irq_vector = 0;
    uint32_t current_firq_vector = 0;
    uint32_t status = 0;
    uint32_t core_status = 0;
    uint32_t spurious_vector = 0;
    uint32_t debug = 0;
    uint32_t fast_irqs = 1;
    int32_t lvlidx = 0;
    std::array<int32_t, 9> level_stack{};
    std::array<uint32_t, 32> aic_smr{};
    std::array<uint32_t, 32> aic_svr{};
};

class ArmAic {
public:
    using IrqCallback = std::function<void(bool asserted)>;

    explicit ArmAic(ArmAicState& state) : s_(state) {}

    void set_irq_callback(IrqCallback cb) { irq_out_ = std::move(cb); }
    void reset();

    void set_irq(int line, bool asserted);

    uint32_t read32(uint32_t offset);
    void write32(uint32_t offset, uint32_t data, uint32_t mask = 0xFFFFFFFFu);

    bool irq_line_asserted() const { return (s_.core_status & ~s_.debug & 2u) != 0; }

private:
    void check_irqs();
    void set_lines();

    void push_level(int lvl) {
        if (s_.lvlidx < 8) {
            s_.level_stack[++s_.lvlidx] = lvl;
        }
    }
    void pop_level() {
        if (s_.lvlidx > 0) {
            --s_.lvlidx;
        }
    }
    int get_level() const { return s_.level_stack[s_.lvlidx]; }

    uint32_t irq_vector_r();
    uint32_t firq_vector_r();

    ArmAicState& s_;
    IrqCallback irq_out_;
};

}  // namespace pgm2
