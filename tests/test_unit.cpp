// license:BSD-3-Clause
// copyright-holders:leoric
// Offline unit tests (no commercial ROMs or decryption keys required).

#include <array>
#include <cassert>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <vector>

#include <dynarmic/frontend/A32/a32_ir_emitter.h>
#include <dynarmic/frontend/A32/a32_types.h>
#include <dynarmic/interface/A32/a32.h>
#include <dynarmic/interface/A32/arch_version.h>
#include <dynarmic/interface/A32/config.h>
#include <dynarmic/ir/terminal.h>

#include "arm_aic.hpp"
#include "arm_priv_filter.hpp"
#include "igs036_crypt.hpp"
#include "pgm2_bus.hpp"
#include "pgm2_machine.hpp"
#include "rom_loader.hpp"

namespace {

bool check1_igs036_synthetic() {
    // Synthetic deterministic key (no game key data).
    std::array<uint8_t, 256> key{};
    for (std::size_t i = 0; i < key.size(); ++i) {
        key[i] = static_cast<uint8_t>((i * 37u + 13u) & 0xFFu);
    }

    pgm2::Igs036Decryptor dec(key.data());

    // 1. Verify decrypt_rom matches element-wise decrypt() across a non-zero word_offset.
    constexpr int kWords = 4096;
    constexpr int kOffset = 0x12345;
    std::vector<uint16_t> buf(kWords);
    std::vector<uint16_t> expected(kWords);
    for (int i = 0; i < kWords; ++i) {
        const uint16_t cipher = static_cast<uint16_t>((i * 0x9E37u) ^ (i >> 3));
        buf[static_cast<std::size_t>(i)] = cipher;
        expected[static_cast<std::size_t>(i)] = dec.decrypt(cipher, kOffset + i);
    }
    dec.decrypt_rom(buf.data(), kWords * 2, kOffset);
    if (buf != expected) {
        std::cerr << "[Check 1] FAIL: decrypt_rom mismatch vs decrypt()\n";
        return false;
    }

    // 2. Verify deobfuscate() + key XOR mask linearity across address bits (covers all triggers & rotations).
    for (int addr : {0x000000, 0x000001, 0x000800, 0x000408, 0x080080, 0x400000, 0x008100, 0x3FFFFF}) {
        const uint16_t mask0 = dec.decrypt(0x0000u, addr) ^ dec.deobfuscate(0x0000u, addr);
        const uint16_t mask1 = dec.decrypt(0xA55Au, addr) ^ dec.deobfuscate(0xA55Au, addr);
        const uint16_t mask2 = dec.decrypt(0xFFFFu, addr) ^ dec.deobfuscate(0xFFFFu, addr);
        if (mask0 != mask1 || mask0 != mask2) {
            std::cerr << "[Check 1] FAIL: XOR mask depended on cipherword at addr=0x"
                      << std::hex << addr << std::dec << "\n";
            return false;
        }
    }

    std::cout << "[Check 1] PASS (Igs036Decryptor synthetic batch/linearity checks)\n";
    return true;
}

bool check2_aic() {
    pgm2::ArmAicState st;
    pgm2::ArmAic aic(st);
    bool irq_line = false;
    aic.set_irq_callback([&](bool asserted) { irq_line = asserted; });
    aic.reset();

    // Configure line 2 (low pri = 2, level-sensitive bit 0x40) and line 5 (high pri = 6, edge bit 0x20)
    aic.write32(0x008u, 0x42u);                 // SMR[2]: pri=2, level
    aic.write32(0x014u, 0x26u);                 // SMR[5]: pri=6, edge
    aic.write32(0x088u, 0x10000200u);           // SVR[2]
    aic.write32(0x094u, 0x10000500u);           // SVR[5]
    aic.write32(0x134u, 0xDEADBEEFu);           // SPU
    aic.write32(0x120u, (1u << 2) | (1u << 5)); // IECR

    // Assert low-priority IRQ 2 -> read IVR -> line clears, stack holds pri=2
    aic.set_irq(2, true);
    if (!irq_line) return false;
    const uint32_t v2 = aic.read32(0x100u);
    if (v2 != 0x10000200u || irq_line || aic.read32(0x108u) != 2u) return false;

    // Preempt with high-priority IRQ 5 -> line asserts -> read IVR pushes pri=6 and auto-clears edge pending
    aic.set_irq(5, true);
    if (!irq_line) return false;
    const uint32_t v5 = aic.read32(0x100u);
    if (v5 != 0x10000500u || irq_line || aic.read32(0x108u) != 5u) return false;
    if ((aic.read32(0x10Cu) & (1u << 5)) != 0u) return false; // edge auto-cleared

    // Pop IRQ 5 via EOICR -> back to pri=2; IRQ 2 still asserted at pri=2 so does NOT re-assert
    aic.write32(0x130u, 0u);
    if (irq_line) return false;

    // Pop IRQ 2 via EOICR -> back to idle pri=-1; IRQ 2 level line still asserted -> re-asserts
    aic.write32(0x130u, 0u);
    if (!irq_line) return false;

    // Deassert level IRQ 2 -> line clears
    aic.set_irq(2, false);
    if (irq_line) return false;

    std::cout << "[Check 2] PASS (Atmel ARM AIC priority stack, nesting, edge/level & EOICR)\n";
    return true;
}

struct PrivTrapRecord {
    uint32_t pc = 0;
    uint32_t insn = 0;
};

class UnitCallbacks final : public Dynarmic::A32::UserCallbacks {
public:
    explicit UnitCallbacks(pgm2::Pgm2Bus& bus) : bus_(bus) {}

    Dynarmic::A32::Jit* jit = nullptr;
    std::vector<PrivTrapRecord> traps;
    bool finished = false;
    uint32_t finish_svc = 0;
    int64_t ticks_left = 10000;

    std::optional<std::uint32_t> MemoryReadCode(Dynarmic::A32::VAddr vaddr) override {
        return bus_.read32(vaddr);
    }

    bool PreCodeReadHook(bool is_thumb, Dynarmic::A32::VAddr pc, Dynarmic::A32::IREmitter& ir) override {
        if (!is_thumb) {
            const uint32_t insn = bus_.read32(pc);
            if (pgm2::is_privileged_arm_insn(insn)) {
                ir.BranchWritePC(ir.Imm32(pc));
                ir.CallSupervisor(ir.Imm32(pgm2::kPrivTrapSvc));
                ir.SetTerm(Dynarmic::IR::Term::CheckHalt{Dynarmic::IR::Term::ReturnToDispatch{}});
                return false;
            }
        }
        return true;
    }

    std::uint8_t MemoryRead8(Dynarmic::A32::VAddr vaddr) override { return bus_.read8(vaddr); }
    std::uint16_t MemoryRead16(Dynarmic::A32::VAddr vaddr) override { return bus_.read16(vaddr); }
    std::uint32_t MemoryRead32(Dynarmic::A32::VAddr vaddr) override { return bus_.read32(vaddr); }
    std::uint64_t MemoryRead64(Dynarmic::A32::VAddr vaddr) override { return bus_.read64(vaddr); }

    void MemoryWrite8(Dynarmic::A32::VAddr vaddr, std::uint8_t value) override { bus_.write8(vaddr, value); }
    void MemoryWrite16(Dynarmic::A32::VAddr vaddr, std::uint16_t value) override { bus_.write16(vaddr, value); }
    void MemoryWrite32(Dynarmic::A32::VAddr vaddr, std::uint32_t value) override { bus_.write32(vaddr, value); }
    void MemoryWrite64(Dynarmic::A32::VAddr vaddr, std::uint64_t value) override { bus_.write64(vaddr, value); }

    void InterpreterFallback(Dynarmic::A32::VAddr pc, std::size_t) override {
        std::cerr << "[Check 3] Unexpected InterpreterFallback at 0x" << std::hex << pc << std::dec << "\n";
        if (jit) jit->HaltExecution();
    }

    void CallSVC(std::uint32_t swi) override {
        if (swi == pgm2::kPrivTrapSvc) {
            const uint32_t pc = jit->Regs()[15];
            const uint32_t insn = bus_.read32(pc);
            traps.push_back({pc, insn});
            jit->Regs()[15] = pc + 4u;
            jit->HaltExecution();
            return;
        }
        finished = true;
        finish_svc = swi;
        if (jit) jit->HaltExecution();
    }

    void ExceptionRaised(Dynarmic::A32::VAddr pc, Dynarmic::A32::Exception ex) override {
        std::cerr << "[Check 3] Unexpected Exception " << static_cast<int>(ex)
                  << " at 0x" << std::hex << pc << std::dec << "\n";
        if (jit) jit->HaltExecution();
    }

    void AddTicks(std::uint64_t ticks) override { ticks_left -= static_cast<int64_t>(ticks); }
    std::uint64_t GetTicksRemaining() override { return ticks_left > 0 ? static_cast<uint64_t>(ticks_left) : 0ULL; }

private:
    pgm2::Pgm2Bus& bus_;
};

bool check3_dynarmic_jit() {
    assert(!pgm2::is_privileged_arm_insn(0xE12FFF1Eu)); // BX LR
    assert(!pgm2::is_privileged_arm_insn(0xE12FFF30u)); // BLX R0
    assert(!pgm2::is_privileged_arm_insn(0xFA000004u)); // BLX imm (0xFxxxxxxx)
    assert(!pgm2::is_privileged_arm_insn(0xE128F000u)); // MSR CPSR_f, R0 (flags only)
    assert(pgm2::is_privileged_arm_insn(0xE121F000u));  // MSR CPSR_c, R0
    assert(pgm2::is_privileged_arm_insn(0xE25EF004u));  // SUBS PC, LR, #4

    pgm2::RomSet empty_roms;
    pgm2::Pgm2MachineState state;
    pgm2::Pgm2Bus bus(empty_roms, state);
    bus.reset();

    // ARM entry at 0x20000000 -> BLX Thumb sum(1..10) at 0x20000020 -> returns to ARM -> 2 privileged insns -> SVC 0x77
    const uint32_t base = 0x20000000u;
    bus.write32(base + 0x00u, 0xE3A0000Au); // MOV r0, #10
    bus.write32(base + 0x04u, 0xE3A01000u); // MOV r1, #0
    bus.write32(base + 0x08u, 0xFA000004u); // BLX 0x20000020 (Thumb)
    bus.write32(base + 0x0Cu, 0xE3A000D3u); // MOV r0, #0xD3
    bus.write32(base + 0x10u, 0xE121F000u); // MSR CPSR_c, r0  [PRIVILEGED #1]
    bus.write32(base + 0x14u, 0xE25EF004u); // SUBS PC, LR, #4 [PRIVILEGED #2]
    bus.write32(base + 0x18u, 0xEF000077u); // SVC #0x77

    // 16-bit Thumb loop at 0x20000020: while (r0 != 0) { r1 += r0; r0--; } bx lr
    bus.write16(base + 0x20u, 0x1809u); // ADDS r1, r1, r0
    bus.write16(base + 0x22u, 0x3801u); // SUBS r0, #1
    bus.write16(base + 0x24u, 0xD1FCu); // BNE  0x20000020
    bus.write16(base + 0x26u, 0x4770u); // BX   LR

    UnitCallbacks cb(bus);
    Dynarmic::A32::UserConfig cfg{};
    cfg.callbacks = &cb;
    cfg.arch_version = Dynarmic::A32::ArchVersion::v5TE;

    Dynarmic::A32::Jit jit(cfg);
    cb.jit = &jit;
    jit.SetCpsr(0x00000010u); // ARM, User mode
    jit.Regs()[15] = base;

    for (int iter = 0; iter < 8 && !cb.finished && cb.ticks_left > 0; ++iter) {
        jit.Run();
        jit.ClearHalt();
    }

    const uint32_t sum = jit.Regs()[1];
    const uint32_t r0 = jit.Regs()[0];
    std::cout << "[Check 3] Thumb sum(1..10) = " << sum << ", r0 = 0x" << std::hex << r0
              << ", traps = " << std::dec << cb.traps.size()
              << ", finish_svc = 0x" << std::hex << cb.finish_svc << std::dec << "\n";

    const bool ok =
        cb.finished &&
        cb.finish_svc == 0x77u &&
        sum == 55u &&
        r0 == 0xD3u &&
        cb.traps.size() == 2u &&
        cb.traps[0].pc == base + 0x10u && cb.traps[0].insn == 0xE121F000u &&
        cb.traps[1].pc == base + 0x14u && cb.traps[1].insn == 0xE25EF004u;

    if (!ok) {
        std::cerr << "[Check 3] FAIL!\n";
        return false;
    }
    std::cout << "[Check 3] PASS (Dynarmic A32 v5TE + BLX Thumb + PreCodeReadHook priv traps)\n";
    return true;
}

bool check4_shared_jit_runtime() {
    // Verify two Pgm2Machine instances sharing one Pgm2JitRuntime (absolute-offset page table)
    // keep completely isolated MainRAM & registers with zero cross-talk.
    auto roms = std::make_shared<pgm2::RomSet>();
    pgm2::Pgm2JitRuntime rt(roms);
    pgm2::Pgm2Machine m1(roms, /*create_own_runtime=*/false);
    pgm2::Pgm2Machine m2(roms, /*create_own_runtime=*/false);

    // Program in MainRAM: load [0x20000100], add constant (1 vs 7), store back, loop forever.
    // m1 increments [0x20000100] by 1; m2 increments [0x20000100] by 7.
    auto load_prog = [](pgm2::Pgm2Machine& m, uint32_t inc, uint32_t init_val) {
        auto& bus = m.bus();
        bus.write32(0x20000100u, init_val);
        // 0x20000000: LDR r0, [pc, #0x10] -> 0x20000018 (=0x20000100)
        // 0x20000004: LDR r1, [r0]
        // 0x20000008: ADD r1, r1, #inc
        // 0x2000000C: STR r1, [r0]
        // 0x20000010: B   0x20000010 (spin until frame end)
        bus.write32(0x20000000u, 0xE59F0010u);
        bus.write32(0x20000004u, 0xE5901000u);
        bus.write32(0x20000008u, 0xE2811000u | (inc & 0xFFu));
        bus.write32(0x2000000Cu, 0xE5801000u);
        bus.write32(0x20000010u, 0xEAFFFFFEu);
        bus.write32(0x20000018u, 0x20000100u);

        pgm2::Pgm2MachineState snap{};
        m.save_snapshot(snap);
        snap.cpu.regs[15] = 0x20000000u;
        snap.cpu.cpsr = 0x000000D3u;  // SVC, IRQ/FIQ disabled
        m.load_snapshot(snap);
    };

    load_prog(m1, 1u, 100u);
    load_prog(m2, 7u, 500u);

    m1.step_frame(rt);
    m2.step_frame(rt);
    m1.step_frame(rt);

    const uint32_t v1 = m1.bus().read32(0x20000100u);
    const uint32_t v2 = m2.bus().read32(0x20000100u);
    const bool ok =
        m1.unexpected_exceptions() == 0 &&
        m2.unexpected_exceptions() == 0 &&
        v1 == 101u &&
        v2 == 507u &&
        m1.pc() == 0x20000010u &&
        m2.pc() == 0x20000010u;

    if (!ok) {
        std::cerr << "[Check 4] FAIL: v1=" << v1 << " (exp 101), v2=" << v2 << " (exp 507)\n";
        return false;
    }
    std::cout << "[Check 4] PASS (Pgm2JitRuntime shared across multiple machines, 0 cross-talk)\n";
    return true;
}

}  // namespace

int main() {
    bool ok = true;
    ok &= check1_igs036_synthetic();
    ok &= check2_aic();
    ok &= check3_dynarmic_jit();
    ok &= check4_shared_jit_runtime();
    return ok ? 0 : 1;
}
