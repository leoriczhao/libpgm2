// license:BSD-3-Clause
// copyright-holders:David Haywood, leoric
// PGM2 2D sprite & tilemap rasterizer ported from MAME 0.264 src/mame/igs/pgm2_v.cpp
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "pgm2_bus.hpp"
#include "rom_loader.hpp"

namespace pgm2 {

constexpr int kScreenW = 448;
constexpr int kScreenH = 224;
constexpr std::size_t kFbBytes = static_cast<std::size_t>(kScreenW) * kScreenH * 4;

constexpr int kVisionW = 112;
constexpr int kVisionH = 56;
constexpr std::size_t kVisionRgbBytes = 3 * static_cast<std::size_t>(kVisionH) * kVisionW;

// VBlank-latched display snapshot matching MAME screen_update() + previous screen_vblank() timing:
//   - sprites come from the VBlank BEFORE the displayed frame
//   - bg/fg/palettes/scroll/lineram come from right BEFORE frame_update() of the displayed frame
struct SpriteLatch {
    std::array<uint8_t, kSpVramSize> sp_videoram{};
    std::array<uint8_t, kSpZoomSize> sp_zoom{};
    uint32_t real_sprite_key = 0;
    bool valid = false;
};

struct DisplayLatch {
    SpriteLatch sprites{};
    std::array<uint8_t, kBgVramSize> bg_videoram{};
    std::array<uint8_t, kFgVramSize> fg_videoram{};
    std::array<uint8_t, kSpPaletteSize> sp_palette{};
    std::array<uint8_t, kBgPaletteSize> bg_palette{};
    std::array<uint8_t, kTxPaletteSize> tx_palette{};
    std::array<uint8_t, kLineRamSize> lineram{};
    uint32_t bgscroll = 0;
    uint32_t fgscroll = 0;
    bool valid = false;
};

// Standalone bit-exact PGM2 2D software rasterizer (448x224 BGRA32 & 4x4 pooled 3x56x112 RGB).
class Pgm2VideoRenderer {
public:
    void render_bgra(
        const RomSet& roms,
        const Pgm2MachineState& state,
        const DisplayLatch* latched_display,
        uint8_t* out_bgra
    );

    void render_vision_rgb_56x112(
        const RomSet& roms,
        const Pgm2MachineState& state,
        const DisplayLatch* latched_display,
        uint8_t* out_rgb_chw
    );

private:
    void draw_sprites(const RomSet& roms, const Pgm2MachineState& state, const SpriteLatch* latched_sprites);

    void draw_sprite_line(
        const uint8_t* mask_rom,
        const uint8_t* colour_rom,
        uint32_t mask_and,
        uint32_t colour_and,
        uint32_t real_sprite_key,
        uint32_t& mask_offset,
        uint32_t& palette_offset,
        int x,
        int realy,
        bool flipx,
        bool reverse,
        uint16_t sizex,
        uint16_t pal,
        uint32_t zoomx_bits,
        uint8_t xrepeats
    );

    void copy_sprites_layer(const uint32_t* sp_pal, uint16_t pri_bit);
    void draw_bg_layer(
        const RomSet& roms,
        const uint8_t* bg_vram,
        const uint8_t* lineram,
        uint32_t bgscroll,
        const uint32_t* bg_pal
    );
    void draw_fg_layer(
        const RomSet& roms,
        const uint8_t* fg_vram,
        uint32_t fgscroll,
        const uint32_t* tx_pal
    );

    std::array<uint16_t, kScreenW * kScreenH> sprite_bitmap_{};
    std::array<uint32_t, kScreenW * kScreenH> bgra_fb_{};
};

}  // namespace pgm2
