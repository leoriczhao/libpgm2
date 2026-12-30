// license:BSD-3-Clause
// copyright-holders:leoric

#include "sta_loader.hpp"

#include <zlib.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace pgm2 {

namespace {

constexpr std::size_t kMameStaHeaderSize = 32;
constexpr uint32_t kOrleg2104cnStaSig = 0x57d65778u;  // bytes 78 57 d6 57 LE
constexpr std::size_t kOrleg2104cnStaPayloadSize = 1122019;  // 0x111EE3

constexpr char kNativeSnapMagic[8] = {'P', 'G', 'M', '2', 'S', 'N', 'A', 'P'};
constexpr uint32_t kNativeSnapVersion = 1;

inline uint8_t rd_u8(const uint8_t* base, std::size_t off) {
    return base[off];
}

inline uint16_t rd_u16_le(const uint8_t* base, std::size_t off) {
    uint16_t v = 0;
    std::memcpy(&v, base + off, sizeof(v));
    return v;
}

inline uint32_t rd_u32_le(const uint8_t* base, std::size_t off) {
    uint32_t v = 0;
    std::memcpy(&v, base + off, sizeof(v));
    return v;
}

inline int32_t rd_i32_le(const uint8_t* base, std::size_t off) {
    int32_t v = 0;
    std::memcpy(&v, base + off, sizeof(v));
    return v;
}

inline int mode_to_bank(uint32_t mode) {
    switch (mode & 0x1Fu) {
        case 0x11: return 1;  // FIQ
        case 0x12: return 2;  // IRQ
        case 0x13: return 3;  // SVC
        case 0x17: return 4;  // ABT
        case 0x1B: return 5;  // UND
        default:   return 0;  // USR / SYS
    }
}

std::vector<uint8_t> read_file_bytes(const std::string& path) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        throw std::runtime_error("cannot open file: " + path);
    }
    const std::streamsize sz = ifs.tellg();
    if (sz < 0) {
        throw std::runtime_error("cannot determine file size: " + path);
    }
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(static_cast<std::size_t>(sz));
    if (sz > 0 && !ifs.read(reinterpret_cast<char*>(buf.data()), sz)) {
        throw std::runtime_error("failed reading file: " + path);
    }
    return buf;
}

}  // namespace

void load_mame_sta(const std::string& sta_path, RomSet& roms, Pgm2MachineState& out) {
    const std::vector<uint8_t> raw = read_file_bytes(sta_path);
    if (raw.size() <= kMameStaHeaderSize) {
        throw std::runtime_error("MAME .sta file too small: " + sta_path);
    }
    if (std::memcmp(raw.data(), "MAMESAVE", 8) != 0) {
        throw std::runtime_error("invalid MAMESAVE magic in: " + sta_path);
    }
    if (raw[8] != 2u || raw[9] != 0u) {
        throw std::runtime_error("unsupported MAME .sta version/endian in: " + sta_path);
    }
    static constexpr char kGameName[] = "orleg2_104cn";
    if (std::memcmp(raw.data() + 10, kGameName, sizeof(kGameName)) != 0) {
        throw std::runtime_error("MAME .sta game name is not orleg2_104cn: " + sta_path);
    }
    const uint32_t sig = rd_u32_le(raw.data(), 28);
    if (sig != kOrleg2104cnStaSig) {
        throw std::runtime_error("unexpected orleg2_104cn .sta signature in: " + sta_path);
    }

    std::vector<uint8_t> blob(kOrleg2104cnStaPayloadSize);
    uLongf dest_len = static_cast<uLongf>(blob.size());
    const int rc = uncompress(
        blob.data(),
        &dest_len,
        raw.data() + kMameStaHeaderSize,
        static_cast<uLong>(raw.size() - kMameStaHeaderSize)
    );
    if (rc != Z_OK || dest_len != kOrleg2104cnStaPayloadSize) {
        throw std::runtime_error("MAME .sta zlib decompress failed or unexpected size: " + sta_path);
    }

    const uint8_t* p = blob.data();
    Pgm2MachineState st{};

    // Atmel ARM AIC (arm_aic/:arm_aic/0/...)
    for (int i = 0; i < 32; ++i) {
        st.aic.aic_smr[i] = rd_u32_le(p, 0x000000u + static_cast<std::size_t>(i) * 4u);
        st.aic.aic_svr[i] = rd_u32_le(p, 0x000080u + static_cast<std::size_t>(i) * 4u);
    }
    st.aic.core_status = rd_u32_le(p, 0x000108u);
    st.aic.current_firq_vector = rd_u32_le(p, 0x00010Cu);
    st.aic.current_irq_vector = rd_u32_le(p, 0x000110u);
    st.aic.debug = rd_u32_le(p, 0x000114u);
    st.aic.fast_irqs = rd_u32_le(p, 0x000118u);
    st.aic.irqs_enabled = rd_u32_le(p, 0x00011Cu);
    st.aic.irqs_pending = rd_u32_le(p, 0x000120u);
    for (int i = 0; i < 9; ++i) {
        st.aic.level_stack[i] = rd_i32_le(p, 0x000124u + static_cast<std::size_t>(i) * 4u);
    }
    st.aic.lvlidx = rd_i32_le(p, 0x000148u);
    st.aic.spurious_vector = rd_u32_le(p, 0x00014Cu);
    st.aic.status = rd_u32_le(p, 0x000150u);

    // ARM946E-S CP15 & TCM
    std::memcpy(st.tcm.dtcm.data(), p + 0x000158u, st.tcm.dtcm.size());
    std::memcpy(st.tcm.itcm.data(), p + 0x004158u, st.tcm.itcm.size());
    st.tcm.cp15_control = rd_u32_le(p, 0x00C158u);
    st.tcm.cp15_dtcm_base = rd_u32_le(p, 0x00C15Cu);
    st.tcm.cp15_dtcm_end = rd_u32_le(p, 0x00C160u);
    st.tcm.cp15_dtcm_reg = rd_u32_le(p, 0x00C164u);
    st.tcm.cp15_dtcm_size = rd_u32_le(p, 0x00C168u);
    st.tcm.cp15_itcm_base = rd_u32_le(p, 0x00C16Cu);
    st.tcm.cp15_itcm_end = rd_u32_le(p, 0x00C170u);
    st.tcm.cp15_itcm_reg = rd_u32_le(p, 0x00C174u);
    st.tcm.cp15_itcm_size = rd_u32_le(p, 0x00C178u);

    // ARM946E-S registers & pending IRQ (arm7core.h layout)
    const uint8_t pending_irq = rd_u8(p, 0x03E447u);
    std::array<uint32_t, 37> m_r{};
    for (int i = 0; i < 37; ++i) {
        m_r[i] = rd_u32_le(p, 0x03E44Fu + static_cast<std::size_t>(i) * 4u);
    }

    for (int i = 0; i < 8; ++i) {
        st.cpu.regs[i] = m_r[i];
    }
    for (int i = 0; i < 5; ++i) {
        st.cpu.r8_usr[i] = m_r[8 + i];
        st.cpu.r8_fiq[i] = m_r[17 + i];
    }
    st.cpu.r13_bank[0] = m_r[13];
    st.cpu.r14_bank[0] = m_r[14];
    st.cpu.spsr_bank[0] = 0;
    st.cpu.regs[15] = m_r[15];
    st.cpu.cpsr = m_r[16];
    st.cpu.r13_bank[1] = m_r[22];
    st.cpu.r14_bank[1] = m_r[23];
    st.cpu.spsr_bank[1] = m_r[24];
    st.cpu.r13_bank[2] = m_r[25];
    st.cpu.r14_bank[2] = m_r[26];
    st.cpu.spsr_bank[2] = m_r[27];
    st.cpu.r13_bank[3] = m_r[28];
    st.cpu.r14_bank[3] = m_r[29];
    st.cpu.spsr_bank[3] = m_r[30];
    st.cpu.r13_bank[4] = m_r[31];
    st.cpu.r14_bank[4] = m_r[32];
    st.cpu.spsr_bank[4] = m_r[33];
    st.cpu.r13_bank[5] = m_r[34];
    st.cpu.r14_bank[5] = m_r[35];
    st.cpu.spsr_bank[5] = m_r[36];

    const int bank = mode_to_bank(st.cpu.cpsr & 0x1Fu);
    for (int i = 0; i < 5; ++i) {
        st.cpu.regs[8 + i] = (bank == 1) ? st.cpu.r8_fiq[i] : st.cpu.r8_usr[i];
    }
    st.cpu.regs[13] = st.cpu.r13_bank[bank];
    st.cpu.regs[14] = st.cpu.r14_bank[bank];
    st.cpu.irq_line = (pending_irq != 0u) || ((st.aic.core_status & ~st.aic.debug & 2u) != 0u);

    // MAME time & pgm2_state
    const uint32_t saved_seconds = rd_u32_le(p, 0x03E9A1u);
    st.elapsed_cycles = static_cast<uint64_t>(saved_seconds) * kCpuClockHz;
    std::memcpy(st.encryption_table.data(), p + 0x03E9D5u, st.encryption_table.size());
    st.has_decrypted = (rd_u8(p, 0x03EAD7u) != 0u);
    st.mcu_last_cmd = rd_u8(p, 0x03EAD9u);
    for (int i = 0; i < 8; ++i) {
        st.mcu_regs[i] = rd_u32_le(p, 0x03EADAu + static_cast<std::size_t>(i) * 4u);
    }
    st.mcu_result0 = rd_u32_le(p, 0x03EAFAu);
    st.mcu_result1 = rd_u32_le(p, 0x03EAFEu);
    st.real_sprite_key = rd_u32_le(p, 0x03EB06u);
    st.share_bank = rd_u16_le(p, 0x03EB0Au);
    std::memcpy(st.shareram.data(), p + 0x03EB0Cu, st.shareram.size());
    st.sprite_key = rd_u32_le(p, 0x03EC0Cu);

    // Memory shares
    std::memcpy(st.bg_palette.data(), p + 0x05EFC3u, st.bg_palette.size());
    std::memcpy(st.bg_videoram.data(), p + 0x060FC3u, st.bg_videoram.size());
    st.bgscroll = rd_u32_le(p, 0x062FC3u);
    std::memcpy(st.fg_videoram.data(), p + 0x062FC7u, st.fg_videoram.size());
    st.fgscroll = rd_u32_le(p, 0x068FC7u);
    std::memcpy(st.lineram.data(), p + 0x068FCBu, st.lineram.size());
    std::memcpy(st.mainram.data(), p + 0x0693CBu, st.mainram.size());
    std::memcpy(st.sp_palette.data(), p + 0x0E93CBu, st.sp_palette.size());
    std::memcpy(st.sp_videoram.data(), p + 0x0ED3CBu, st.sp_videoram.size());
    std::memcpy(st.sp_zoom.data(), p + 0x0EF3CBu, st.sp_zoom.size());
    std::memcpy(st.sram.data(), p + 0x0EF5CBu, st.sram.size());
    std::memcpy(st.tx_palette.data(), p + 0x0FF5CBu, st.tx_palette.size());
    st.vidmode = rd_u32_le(p, 0x0FFDCBu);

    // Neutral inputs & inactive MCU timer
    st.inputs0 = 0xFFFFFFFFu;
    st.inputs1 = 0xFFFFFFFFu;
    st.mcu_timer_active = false;
    st.mcu_timer_target_cycle = 0;

    if (st.has_decrypted) {
        ensure_rom_decrypted(roms, st.encryption_table.data());
    }

    out = st;
}

void save_native_snapshot(const std::string& snap_path, const Pgm2MachineState& state) {
    std::ofstream ofs(snap_path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        throw std::runtime_error("cannot write native snapshot: " + snap_path);
    }
    const uint32_t version = kNativeSnapVersion;
    const uint32_t state_size = static_cast<uint32_t>(sizeof(Pgm2MachineState));
    ofs.write(kNativeSnapMagic, sizeof(kNativeSnapMagic));
    ofs.write(reinterpret_cast<const char*>(&version), sizeof(version));
    ofs.write(reinterpret_cast<const char*>(&state_size), sizeof(state_size));
    ofs.write(reinterpret_cast<const char*>(&state), sizeof(Pgm2MachineState));
    if (!ofs) {
        throw std::runtime_error("failed writing native snapshot: " + snap_path);
    }
}

void load_native_snapshot(const std::string& snap_path, RomSet& roms, Pgm2MachineState& out) {
    std::ifstream ifs(snap_path, std::ios::binary);
    if (!ifs) {
        throw std::runtime_error("cannot open native snapshot: " + snap_path);
    }
    char magic[8]{};
    uint32_t version = 0;
    uint32_t state_size = 0;
    ifs.read(magic, sizeof(magic));
    ifs.read(reinterpret_cast<char*>(&version), sizeof(version));
    ifs.read(reinterpret_cast<char*>(&state_size), sizeof(state_size));
    if (!ifs || std::memcmp(magic, kNativeSnapMagic, sizeof(kNativeSnapMagic)) != 0) {
        throw std::runtime_error("invalid native snapshot header: " + snap_path);
    }
    if (version != kNativeSnapVersion || state_size != sizeof(Pgm2MachineState)) {
        throw std::runtime_error("incompatible native snapshot version/size: " + snap_path);
    }
    Pgm2MachineState st{};
    ifs.read(reinterpret_cast<char*>(&st), sizeof(Pgm2MachineState));
    if (!ifs) {
        throw std::runtime_error("truncated native snapshot: " + snap_path);
    }
    if (st.has_decrypted) {
        ensure_rom_decrypted(roms, st.encryption_table.data());
    }
    out = st;
}

}  // namespace pgm2
