// license:BSD-3-Clause
// copyright-holders:David Haywood, leoric
// PGM2 2D sprite & tilemap rasterizer ported from MAME 0.264 src/mame/igs/pgm2_v.cpp

#include "pgm2_video.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <stdexcept>

namespace pgm2 {

namespace {

inline uint32_t rd_u32_le(const uint8_t* p) {
    uint32_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

inline uint32_t load_palette_word(const uint8_t* base, std::size_t idx) {
    return 0xFF000000u | (rd_u32_le(base + idx * 4u) & 0x00FFFFFFu);
}

inline void skip_sprite_chunk(uint32_t& palette_offset, uint32_t maskdata, bool reverse, uint32_t colour_and) {
    const uint32_t bits = static_cast<uint32_t>(std::popcount(maskdata));
    if (!reverse) {
        palette_offset += bits;
    } else {
        palette_offset -= bits;
    }
    palette_offset &= colour_and;
}

}  // namespace

void Pgm2VideoRenderer::draw_sprite_line(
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
) {
    const bool on_screen_y = (realy >= 0 && realy < kScreenH);
    const int zoomx_pop = std::popcount(zoomx_bits);
    int realxdraw = (flipx ^ reverse) ? (zoomx_pop * static_cast<int>(sizex) - 1) : 0;
    const int realdraw_inc = (flipx != reverse) ? -1 : 1;
    const int palette_inc = reverse ? -1 : 1;
    uint16_t* const row_dst = on_screen_y ? (sprite_bitmap_.data() + static_cast<std::size_t>(realy) * kScreenW) : nullptr;
    const uint16_t pal_base = static_cast<uint16_t>(pal * 0x40u);

    for (uint16_t xdraw = 0; xdraw < sizex; ++xdraw) {
        uint32_t maskdata = (static_cast<uint32_t>(mask_rom[(mask_offset + 0u) & mask_and]) << 24) |
                            (static_cast<uint32_t>(mask_rom[(mask_offset + 1u) & mask_and]) << 16) |
                            (static_cast<uint32_t>(mask_rom[(mask_offset + 2u) & mask_and]) << 8) |
                            static_cast<uint32_t>(mask_rom[(mask_offset + 3u) & mask_and]);
        maskdata ^= real_sprite_key;

        if (reverse) {
            mask_offset -= 4u;
        } else {
            mask_offset += 4u;
        }
        mask_offset &= mask_and;

        if (!on_screen_y) {
            skip_sprite_chunk(palette_offset, maskdata, reverse, colour_and);
            continue;
        }

        if (maskdata == 0u) {
            const int adv = (xrepeats != 0u) ? (static_cast<int>(xrepeats) * 32 + zoomx_pop) : zoomx_pop;
            realxdraw += adv * realdraw_inc;
            continue;
        }

        for (int xchunk = 0; xchunk < 32; ++xchunk) {
            const int bit = reverse ? xchunk : (31 - xchunk);
            const uint32_t pix = (maskdata >> bit) & 1u;
            const uint32_t xzoombit = (zoomx_bits >> bit) & 1u;

            if (pix != 0u) {
                const uint16_t pendat = static_cast<uint16_t>((colour_rom[palette_offset] & 0x3Fu) + pal_base);
                if (xrepeats != 0u) {
                    const int reps = static_cast<int>(xrepeats) + static_cast<int>(xzoombit);
                    for (int r = 0; r < reps; ++r) {
                        const int rx = x + realxdraw;
                        if (rx >= 0 && rx < kScreenW) {
                            row_dst[rx] = pendat;
                        }
                        realxdraw += realdraw_inc;
                    }
                } else {
                    if (xzoombit != 0u) {
                        const int rx = x + realxdraw;
                        if (rx >= 0 && rx < kScreenW) {
                            row_dst[rx] = pendat;
                        }
                        realxdraw += realdraw_inc;
                    }
                }
                palette_offset = static_cast<uint32_t>(static_cast<int32_t>(palette_offset) + palette_inc) & colour_and;
            } else {
                if (xrepeats != 0u) {
                    realxdraw += (static_cast<int>(xrepeats) + static_cast<int>(xzoombit)) * realdraw_inc;
                } else if (xzoombit != 0u) {
                    realxdraw += realdraw_inc;
                }
            }
        }
    }
}

void Pgm2VideoRenderer::draw_sprites(
    const RomSet& roms,
    const Pgm2MachineState& state,
    const SpriteLatch* latched_sprites
) {
    sprite_bitmap_.fill(0x8000u);

    const uint8_t* sp_vram = (latched_sprites && latched_sprites->valid)
        ? latched_sprites->sp_videoram.data()
        : state.sp_videoram.data();
    const uint8_t* sp_zoom = (latched_sprites && latched_sprites->valid)
        ? latched_sprites->sp_zoom.data()
        : state.sp_zoom.data();
    const uint32_t real_sprite_key = (latched_sprites && latched_sprites->valid)
        ? latched_sprites->real_sprite_key
        : state.real_sprite_key;

    const uint8_t* mask_rom = roms.sprites_mask_rom.data();
    const uint8_t* colour_rom = roms.sprites_colour_rom.data();
    const uint32_t mask_and = static_cast<uint32_t>(roms.sprites_mask_rom.size() - 1u);
    const uint32_t colour_and = static_cast<uint32_t>(roms.sprites_colour_rom.size() - 1u);

    const int num_u32 = static_cast<int>(kSpVramSize / 4u);
    int endoflist = -1;
    for (int i = 0; i < num_u32; i += 4) {
        if ((rd_u32_le(sp_vram + static_cast<std::size_t>(i + 2) * 4u) & 0x80000000u) != 0u) {
            endoflist = i;
            break;
        }
    }
    if (endoflist <= 0) {
        return;
    }

    for (int i = 0; i < endoflist - 2; i += 4) {
        const uint32_t w0 = rd_u32_le(sp_vram + static_cast<std::size_t>(i + 0) * 4u);
        const uint32_t w1 = rd_u32_le(sp_vram + static_cast<std::size_t>(i + 1) * 4u);
        const uint32_t w2 = rd_u32_le(sp_vram + static_cast<std::size_t>(i + 2) * 4u);
        const uint32_t w3 = rd_u32_le(sp_vram + static_cast<std::size_t>(i + 3) * 4u);

        if ((w0 & 0x40000000u) != 0u) {
            continue;  // disable flag
        }

        int x = static_cast<int>(w0 & 0x000007FFu);
        int y = static_cast<int>((w0 & 0x003FF800u) >> 11);
        if (x & 0x400) x -= 0x800;
        if (y & 0x400) y -= 0x800;

        uint16_t pal = static_cast<uint16_t>((w0 & 0x0FC00000u) >> 22);
        const uint16_t pri = static_cast<uint16_t>((w0 >> 31) & 1u);
        pal |= static_cast<uint16_t>(pri << 6);

        const uint16_t sizex = static_cast<uint16_t>(w1 & 0x0000003Fu);
        const uint16_t sizey = static_cast<uint16_t>((w1 & 0x00007FC0u) >> 6);
        const uint8_t zoomx = static_cast<uint8_t>((w1 & 0x007F0000u) >> 16);
        const bool flipx = ((w1 & 0x00800000u) != 0u);
        const uint8_t zoomy = static_cast<uint8_t>((w1 & 0x7F000000u) >> 24);
        const bool reverse = ((w1 & 0x80000000u) != 0u);

        uint32_t mask_offset = w2 << 1;
        if (reverse) {
            mask_offset -= 2u;
        }
        mask_offset &= mask_and;
        uint32_t palette_offset = w3 & colour_and;

        const uint32_t zoomx_bits = rd_u32_le(sp_zoom + static_cast<std::size_t>(zoomx) * 4u);
        const uint32_t zoomy_bits = rd_u32_le(sp_zoom + static_cast<std::size_t>(zoomy) * 4u);
        const uint8_t xrepeats = static_cast<uint8_t>((zoomx & 0x60u) >> 5);
        const uint8_t yrepeats = static_cast<uint8_t>((zoomy & 0x60u) >> 5);

        int realy = y;
        for (int ydraw = 0; ydraw < static_cast<int>(sizey); ++ydraw) {
            const uint32_t zoomy_bit = (zoomy_bits >> (ydraw & 0x1F)) & 1u;
            if (yrepeats != 0u) {
                const uint32_t pre_palette_offset = palette_offset;
                const uint32_t pre_mask_offset = mask_offset;
                const int reps = static_cast<int>(yrepeats) + static_cast<int>(zoomy_bit);
                for (int r = 0; r < reps; ++r) {
                    palette_offset = pre_palette_offset;
                    mask_offset = pre_mask_offset;
                    draw_sprite_line(
                        mask_rom, colour_rom, mask_and, colour_and, real_sprite_key,
                        mask_offset, palette_offset, x, realy, flipx, reverse,
                        sizex, pal, zoomx_bits, xrepeats
                    );
                    ++realy;
                }
            } else {
                draw_sprite_line(
                    mask_rom, colour_rom, mask_and, colour_and, real_sprite_key,
                    mask_offset, palette_offset, x, realy, flipx, reverse,
                    sizex, pal, zoomx_bits, xrepeats
                );
                if (zoomy_bit != 0u) {
                    ++realy;
                }
            }
        }
    }
}

void Pgm2VideoRenderer::copy_sprites_layer(const uint32_t* sp_pal, uint16_t pri_bit) {
    const uint16_t target = static_cast<uint16_t>(pri_bit << 12);
    for (std::size_t i = 0; i < static_cast<std::size_t>(kScreenW) * kScreenH; ++i) {
        const uint16_t pix = sprite_bitmap_[i];
        if (pix != 0x8000u && (pix & 0x1000u) == target) {
            bgra_fb_[i] = sp_pal[pix & 0x0FFFu];
        }
    }
}

void Pgm2VideoRenderer::draw_bg_layer(
    const RomSet& roms,
    const uint8_t* bg_vram,
    const uint8_t* lineram,
    uint32_t bgscroll,
    const uint32_t* bg_pal
) {
    const uint32_t base_scrollx = bgscroll & 0xFFFFu;
    const uint32_t scrolly = (bgscroll >> 16) & 0xFFFFu;
    const uint8_t* bgtile = roms.bgtile_rom.data();

    for (int y = 0; y < kScreenH; ++y) {
        const uint32_t lw = rd_u32_le(lineram + static_cast<std::size_t>(y >> 1) * 4u);
        const uint32_t linescroll = (y & 1) ? ((lw >> 16) & 0xFFFFu) : (lw & 0xFFFFu);
        const uint32_t ty = (static_cast<uint32_t>(y) + scrolly) & 0x3FFu;
        const uint32_t tile_row = ty >> 5;
        const uint32_t in_y = ty & 31u;
        const uint32_t row_scrollx = (base_scrollx + linescroll) & 0x7FFu;

        uint32_t* dst = bgra_fb_.data() + static_cast<std::size_t>(y) * kScreenW;
        int x = 0;
        while (x < kScreenW) {
            const uint32_t tx = (row_scrollx + static_cast<uint32_t>(x)) & 0x7FFu;
            const uint32_t tile_col = tx >> 5;
            const uint32_t in_x_start = tx & 31u;
            const int span = std::min(kScreenW - x, static_cast<int>(32u - in_x_start));

            const uint32_t entry = rd_u32_le(bg_vram + (tile_row * 64u + tile_col) * 4u);
            const uint32_t tileno = entry & 0x3FFFu;
            const uint32_t colour = (entry >> 18) & 0x0Fu;
            const uint32_t flipxy = (entry >> 23) & 3u;
            // TILE_FLIPXY: bit 0 -> flipy, bit 1 -> flipx
            const bool flipy = (flipxy & 1u) != 0u;
            const bool flipx = (flipxy & 2u) != 0u;

            const uint32_t src_y = flipy ? (31u - in_y) : in_y;
            const uint8_t* tile_row_ptr = bgtile + static_cast<std::size_t>(tileno) * 1024u + src_y * 32u;
            const uint32_t* pal_base = bg_pal + colour * 128u;

            if (!flipx) {
                for (int dx = 0; dx < span; ++dx) {
                    const uint8_t pen = tile_row_ptr[in_x_start + static_cast<uint32_t>(dx)];
                    if (pen != 0u) {
                        dst[x + dx] = pal_base[pen];
                    }
                }
            } else {
                for (int dx = 0; dx < span; ++dx) {
                    const uint8_t pen = tile_row_ptr[31u - (in_x_start + static_cast<uint32_t>(dx))];
                    if (pen != 0u) {
                        dst[x + dx] = pal_base[pen];
                    }
                }
            }
            x += span;
        }
    }
}

void Pgm2VideoRenderer::draw_fg_layer(
    const RomSet& roms,
    const uint8_t* fg_vram,
    uint32_t fgscroll,
    const uint32_t* tx_pal
) {
    const uint32_t fg_scrollx = fgscroll & 0xFFFFu;
    const uint32_t fg_scrolly = (fgscroll >> 16) & 0xFFFFu;
    const uint8_t* tiles = roms.tiles_rom.data();

    for (int y = 0; y < kScreenH; ++y) {
        const uint32_t fy = (static_cast<uint32_t>(y) + fg_scrolly) & 511u;
        const uint32_t tile_row = fy >> 3;
        const uint32_t in_y = fy & 7u;

        uint32_t* dst = bgra_fb_.data() + static_cast<std::size_t>(y) * kScreenW;
        int x = 0;
        while (x < kScreenW) {
            const uint32_t fx = (fg_scrollx + static_cast<uint32_t>(x)) % 768u;
            const uint32_t tile_col = fx >> 3;
            const uint32_t in_x_start = fx & 7u;
            const int span = std::min(kScreenW - x, static_cast<int>(8u - in_x_start));

            const uint32_t entry = rd_u32_le(fg_vram + (tile_row * 96u + tile_col) * 4u);
            const uint32_t tileno = entry & 0xFFFFu;
            const uint32_t colour = (entry >> 18) & 0x1Fu;
            const uint32_t flipxy = (entry >> 23) & 3u;
            // TILE_FLIPXY: bit 0 -> flipy, bit 1 -> flipx
            const bool flipy = (flipxy & 1u) != 0u;
            const bool flipx = (flipxy & 2u) != 0u;

            const uint32_t src_y = flipy ? (7u - in_y) : in_y;
            const uint8_t* tile_row_ptr = tiles + static_cast<std::size_t>(tileno) * 32u + src_y * 4u;
            const uint32_t* pal_base = tx_pal + colour * 16u;

            for (int dx = 0; dx < span; ++dx) {
                const uint32_t sx = flipx
                    ? (7u - (in_x_start + static_cast<uint32_t>(dx)))
                    : (in_x_start + static_cast<uint32_t>(dx));
                const uint8_t byte = tile_row_ptr[sx >> 1];
                const uint8_t pen = (sx & 1u) ? static_cast<uint8_t>(byte >> 4) : static_cast<uint8_t>(byte & 0x0Fu);
                if (pen != 0u) {
                    dst[x + dx] = pal_base[pen];
                }
            }
            x += span;
        }
    }
}

void Pgm2VideoRenderer::render_bgra(
    const RomSet& roms,
    const Pgm2MachineState& state,
    const DisplayLatch* latched_display,
    uint8_t* out_bgra
) {
    if (!roms.gfx_loaded) {
        throw std::runtime_error("GFX ROMs are not loaded; call ensure_gfx_loaded() first");
    }

    const bool use_latch = (latched_display != nullptr && latched_display->valid);
    const SpriteLatch* sp_latch = use_latch ? &latched_display->sprites : nullptr;
    const uint8_t* sp_pal_raw = use_latch ? latched_display->sp_palette.data() : state.sp_palette.data();
    const uint8_t* bg_pal_raw = use_latch ? latched_display->bg_palette.data() : state.bg_palette.data();
    const uint8_t* tx_pal_raw = use_latch ? latched_display->tx_palette.data() : state.tx_palette.data();
    const uint8_t* bg_vram = use_latch ? latched_display->bg_videoram.data() : state.bg_videoram.data();
    const uint8_t* fg_vram = use_latch ? latched_display->fg_videoram.data() : state.fg_videoram.data();
    const uint8_t* lineram = use_latch ? latched_display->lineram.data() : state.lineram.data();
    const uint32_t bgscroll = use_latch ? latched_display->bgscroll : state.bgscroll;
    const uint32_t fgscroll = use_latch ? latched_display->fgscroll : state.fgscroll;

    std::array<uint32_t, kSpPaletteSize / 4u> sp_pal{};
    std::array<uint32_t, kBgPaletteSize / 4u> bg_pal{};
    std::array<uint32_t, kTxPaletteSize / 4u> tx_pal{};
    for (std::size_t i = 0; i < sp_pal.size(); ++i) {
        sp_pal[i] = load_palette_word(sp_pal_raw, i);
    }
    for (std::size_t i = 0; i < bg_pal.size(); ++i) {
        bg_pal[i] = load_palette_word(bg_pal_raw, i);
    }
    for (std::size_t i = 0; i < tx_pal.size(); ++i) {
        tx_pal[i] = load_palette_word(tx_pal_raw, i);
    }

    // Pass 1: software rasterize sprites into index+priority bitmap
    draw_sprites(roms, state, sp_latch);

    // Pass 2: fill background color
    bgra_fb_.fill(bg_pal[0]);

    // Pass 3: low-priority sprites (pri == 1)
    copy_sprites_layer(sp_pal.data(), 1u);

    // Pass 4: BG 32x32 tilemap with per-line scroll
    draw_bg_layer(roms, bg_vram, lineram, bgscroll, bg_pal.data());

    // Pass 5: high-priority sprites (pri == 0)
    copy_sprites_layer(sp_pal.data(), 0u);

    // Pass 6: FG 8x8 text/HUD tilemap
    draw_fg_layer(roms, fg_vram, fgscroll, tx_pal.data());

    if (out_bgra != reinterpret_cast<uint8_t*>(bgra_fb_.data())) {
        std::memcpy(out_bgra, bgra_fb_.data(), kFbBytes);
    }
}

void Pgm2VideoRenderer::render_vision_rgb_56x112(
    const RomSet& roms,
    const Pgm2MachineState& state,
    const DisplayLatch* latched_display,
    uint8_t* out_rgb_chw
) {
    render_bgra(roms, state, latched_display, reinterpret_cast<uint8_t*>(bgra_fb_.data()));

    constexpr std::size_t kPlane = static_cast<std::size_t>(kVisionH) * kVisionW;
    uint8_t* out_r = out_rgb_chw;
    uint8_t* out_g = out_rgb_chw + kPlane;
    uint8_t* out_b = out_rgb_chw + 2u * kPlane;

    for (int by = 0; by < kVisionH; ++by) {
        const int y0 = by * 4;
        for (int bx = 0; bx < kVisionW; ++bx) {
            const int x0 = bx * 4;
            uint32_t max_r = 0, max_g = 0, max_b = 0;
            uint32_t sum_r = 0, sum_g = 0, sum_b = 0;
            for (int dy = 0; dy < 4; ++dy) {
                const uint32_t* row = bgra_fb_.data() + static_cast<std::size_t>(y0 + dy) * kScreenW + x0;
                for (int dx = 0; dx < 4; ++dx) {
                    const uint32_t px = row[dx];  // 0xFFRRGGBB
                    const uint32_t b = px & 0xFFu;
                    const uint32_t g = (px >> 8) & 0xFFu;
                    const uint32_t r = (px >> 16) & 0xFFu;
                    if (r > max_r) max_r = r;
                    if (g > max_g) max_g = g;
                    if (b > max_b) max_b = b;
                    sum_r += r;
                    sum_g += g;
                    sum_b += b;
                }
            }
            const std::size_t idx = static_cast<std::size_t>(by) * kVisionW + static_cast<std::size_t>(bx);
            out_r[idx] = static_cast<uint8_t>((max_r + (sum_r >> 4)) >> 1);
            out_g[idx] = static_cast<uint8_t>((max_g + (sum_g >> 4)) >> 1);
            out_b[idx] = static_cast<uint8_t>((max_b + (sum_b >> 4)) >> 1);
        }
    }
}

}  // namespace pgm2
