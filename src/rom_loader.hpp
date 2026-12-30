// license:BSD-3-Clause
// copyright-holders:David Haywood, Xing Xing, Andreas Naive, leoric
// Sprite ROM unscrambling tables (u12/u16/colour) and ROM layout ported from MAME 0.264 src/mame/igs/pgm2.cpp
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace pgm2 {

constexpr std::size_t kInternalRomSize = 0x0004000;      // 16 KB
constexpr std::size_t kMainRomSize = 0x1000000;          // 16 MB address window (low 8 MB populated for orleg2_104cn)
constexpr std::size_t kDefaultSramSize = 0x0010000;      // 64 KB
constexpr std::size_t kTilesRomSize = 0x00200000;        // 2 MB (ig-a_text.u4)
constexpr std::size_t kBgTileRomSize = 0x01000000;       // 16 MB (bgl + bgh)
constexpr std::size_t kSpritesMaskRomSize = 0x02000000;  // 32 MB (bml + bmh)
constexpr std::size_t kSpritesColourRomSize = 0x04000000;// 64 MB (cgl + cgh)

// Immutable ROM images shared read-only across all worker instances.
struct RomSet {
    std::string zip_path;
    std::array<uint8_t, kInternalRomSize> internal_rom{};
    std::vector<uint8_t> mainrom_encrypted;   // 16 MB
    std::vector<uint8_t> mainrom_decrypted;   // 16 MB (populated on offline or first decryption)
    std::array<uint8_t, kDefaultSramSize> default_sram{};
    bool has_decrypted = false;

    // Lazily populated only when vision rendering is enabled.
    std::vector<uint8_t> tiles_rom;           // 2 MB
    std::vector<uint8_t> bgtile_rom;          // 16 MB (bytes pre-masked & 0x7F)
    std::vector<uint8_t> sprites_mask_rom;    // 32 MB (u12/u16 decoded)
    std::vector<uint8_t> sprites_colour_rom;  // 64 MB (colour decoded & pre-masked & 0x3F)
    bool gfx_loaded = false;

    std::shared_ptr<std::mutex> decrypt_mutex = std::make_shared<std::mutex>();

    RomSet() : mainrom_encrypted(kMainRomSize, 0), mainrom_decrypted(kMainRomSize, 0) {}
};

// Loads and CRC32-verifies orleg2_104cn files directly from MAME's orleg2.zip.
RomSet load_orleg2_104cn_from_zip(const std::string& zip_path);

// Thread-safe one-shot decryption of mainrom_encrypted into mainrom_decrypted.
void ensure_rom_decrypted(RomSet& roms, const uint8_t key_table[256]);

// Thread-safe lazy load and decode of the 7 GFX ROMs required for 2D rendering.
void ensure_gfx_loaded(RomSet& roms);

}  // namespace pgm2
