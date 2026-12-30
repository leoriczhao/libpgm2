// license:BSD-3-Clause
// copyright-holders:Steve Ellenoff, R. Belmont, Ryan Holtz, leoric
// ARM946E-S CP15/TCM behavior ported from MAME 0.264 src/devices/cpu/arm7/arm7.cpp
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>

#include <dynarmic/interface/A32/coprocessor.h>

namespace pgm2 {

// ARM946E-S CP15 + ITCM (32 KB) + DTCM (16 KB) state (trivially copyable for snapshot reset).
struct Arm946TcmState {
    std::array<uint8_t, 0x8000> itcm{};
    std::array<uint8_t, 0x4000> dtcm{};

    uint32_t cp15_control = 0x78u;
    uint32_t cp15_itcm_reg = 0;
    uint32_t cp15_dtcm_reg = 0;

    uint32_t cp15_itcm_base = 0xFFFFFFFFu;
    uint32_t cp15_itcm_size = 0;
    uint32_t cp15_itcm_end = 0;

    uint32_t cp15_dtcm_base = 0xFFFFFFFFu;
    uint32_t cp15_dtcm_size = 0;
    uint32_t cp15_dtcm_end = 0;
};

class Arm946CP15 final : public Dynarmic::A32::Coprocessor {
public:
    using InvalidateCallback = std::function<void()>;

    explicit Arm946CP15(Arm946TcmState& state);

    void set_invalidate_callback(InvalidateCallback cb) { invalidate_cb_ = std::move(cb); }
    void reset();
    void refresh_tcm();

    std::optional<Callback> CompileInternalOperation(
        bool two, unsigned opc1,
        Dynarmic::A32::CoprocReg CRd,
        Dynarmic::A32::CoprocReg CRn,
        Dynarmic::A32::CoprocReg CRm,
        unsigned opc2
    ) override;

    CallbackOrAccessOneWord CompileSendOneWord(
        bool two, unsigned opc1,
        Dynarmic::A32::CoprocReg CRn,
        Dynarmic::A32::CoprocReg CRm,
        unsigned opc2
    ) override;

    CallbackOrAccessTwoWords CompileSendTwoWords(
        bool two, unsigned opc,
        Dynarmic::A32::CoprocReg CRm
    ) override;

    CallbackOrAccessOneWord CompileGetOneWord(
        bool two, unsigned opc1,
        Dynarmic::A32::CoprocReg CRn,
        Dynarmic::A32::CoprocReg CRm,
        unsigned opc2
    ) override;

    CallbackOrAccessTwoWords CompileGetTwoWords(
        bool two, unsigned opc,
        Dynarmic::A32::CoprocReg CRm
    ) override;

    std::optional<Callback> CompileLoadWords(
        bool two, bool long_transfer,
        Dynarmic::A32::CoprocReg CRd,
        std::optional<std::uint8_t> option
    ) override;

    std::optional<Callback> CompileStoreWords(
        bool two, bool long_transfer,
        Dynarmic::A32::CoprocReg CRd,
        std::optional<std::uint8_t> option
    ) override;

private:
    static std::uint64_t write_control_cb(void* arg, std::uint32_t value, std::uint32_t);
    static std::uint64_t write_dtcm_cb(void* arg, std::uint32_t value, std::uint32_t);
    static std::uint64_t write_itcm_cb(void* arg, std::uint32_t value, std::uint32_t);
    static std::uint64_t write_cache_cb(void* arg, std::uint32_t value, std::uint32_t);
    static std::uint64_t write_noop_cb(void*, std::uint32_t, std::uint32_t);
    static std::uint64_t read_zero_cb(void*, std::uint32_t, std::uint32_t);

    void refresh_dtcm();
    void refresh_itcm();

    Arm946TcmState& s_;
    InvalidateCallback invalidate_cb_;

    // Constant read-only backing words for MCR/MRC pointer fast-paths
    uint32_t chip_id_ = 0x41059461u;
    uint32_t cache_id_ = 0x0F0D2112u;
    uint32_t tcm_size_ = (6u << 6) | (5u << 18);
};

}  // namespace pgm2
