// license:BSD-3-Clause
// copyright-holders:David Haywood, Xing Xing, Andreas Naive, leoric
// Sprite ROM unscrambling tables (u12/u16/colour) and ROM layout ported from MAME 0.264 src/mame/igs/pgm2.cpp

#include "rom_loader.hpp"
#include "igs036_crypt.hpp"

#include <zlib.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace pgm2 {

namespace {

uint16_t read_u16_le(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

struct ZipEntry {
    uint16_t method = 0;
    uint32_t crc32 = 0;
    uint32_t comp_size = 0;
    uint32_t uncomp_size = 0;
    uint32_t local_header_offset = 0;
};

std::unordered_map<std::string, ZipEntry> parse_zip_directory(const std::vector<uint8_t>& buf) {
    if (buf.size() < 22) {
        throw std::runtime_error("zip file too small");
    }

    // Locate End of Central Directory signature 0x06054b50 from end
    std::size_t eocd = std::string::npos;
    const std::size_t min_pos = (buf.size() > 65557) ? (buf.size() - 65557) : 0;
    for (std::size_t i = buf.size() - 22 + 1; i-- > min_pos;) {
        if (read_u32_le(buf.data() + i) == 0x06054b50u) {
            eocd = i;
            break;
        }
    }
    if (eocd == std::string::npos) {
        throw std::runtime_error("zip EOCD signature not found");
    }

    const uint16_t entry_count = read_u16_le(buf.data() + eocd + 10);
    const uint32_t cd_offset = read_u32_le(buf.data() + eocd + 16);

    std::unordered_map<std::string, ZipEntry> entries;
    std::size_t pos = cd_offset;
    for (uint16_t i = 0; i < entry_count; ++i) {
        if (pos + 46 > buf.size() || read_u32_le(buf.data() + pos) != 0x02014b50u) {
            throw std::runtime_error("invalid zip central directory entry");
        }
        ZipEntry e;
        e.method = read_u16_le(buf.data() + pos + 10);
        e.crc32 = read_u32_le(buf.data() + pos + 16);
        e.comp_size = read_u32_le(buf.data() + pos + 20);
        e.uncomp_size = read_u32_le(buf.data() + pos + 24);
        const uint16_t name_len = read_u16_le(buf.data() + pos + 28);
        const uint16_t extra_len = read_u16_le(buf.data() + pos + 30);
        const uint16_t comment_len = read_u16_le(buf.data() + pos + 32);
        e.local_header_offset = read_u32_le(buf.data() + pos + 42);

        if (pos + 46 + name_len > buf.size()) {
            throw std::runtime_error("truncated zip filename");
        }
        std::string name(reinterpret_cast<const char*>(buf.data() + pos + 46), name_len);
        entries.emplace(std::move(name), e);
        pos += 46 + name_len + extra_len + comment_len;
    }
    return entries;
}

std::vector<uint8_t> extract_entry(
    const std::vector<uint8_t>& buf,
    const std::unordered_map<std::string, ZipEntry>& entries,
    const std::string& name,
    std::size_t expected_size,
    uint32_t expected_crc
) {
    auto it = entries.find(name);
    if (it == entries.end()) {
        throw std::runtime_error("missing zip entry: " + name);
    }
    const ZipEntry& e = it->second;
    if (e.uncomp_size != expected_size) {
        throw std::runtime_error("unexpected size for " + name);
    }
    if (e.local_header_offset + 30 > buf.size() ||
        read_u32_le(buf.data() + e.local_header_offset) != 0x04034b50u) {
        throw std::runtime_error("invalid local header for " + name);
    }
    const uint16_t name_len = read_u16_le(buf.data() + e.local_header_offset + 26);
    const uint16_t extra_len = read_u16_le(buf.data() + e.local_header_offset + 28);
    const std::size_t data_off = e.local_header_offset + 30 + name_len + extra_len;
    if (data_off + e.comp_size > buf.size()) {
        throw std::runtime_error("truncated zip entry data: " + name);
    }

    std::vector<uint8_t> out(expected_size);
    if (e.method == 0) {
        std::memcpy(out.data(), buf.data() + data_off, expected_size);
    } else if (e.method == 8) {
        z_stream zs{};
        zs.next_in = const_cast<Bytef*>(buf.data() + data_off);
        zs.avail_in = static_cast<uInt>(e.comp_size);
        zs.next_out = out.data();
        zs.avail_out = static_cast<uInt>(out.size());
        if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
            throw std::runtime_error("inflateInit2 failed for " + name);
        }
        const int rc = inflate(&zs, Z_FINISH);
        inflateEnd(&zs);
        if (rc != Z_STREAM_END || zs.total_out != expected_size) {
            throw std::runtime_error("inflate failed for " + name);
        }
    } else {
        throw std::runtime_error("unsupported zip compression method for " + name);
    }

    const uint32_t actual_crc = static_cast<uint32_t>(
        crc32(crc32(0L, Z_NULL, 0), out.data(), static_cast<uInt>(out.size()))
    );
    if (actual_crc != expected_crc) {
        throw std::runtime_error("CRC32 mismatch for " + name);
    }
    return out;
}

}  // namespace

RomSet load_orleg2_104cn_from_zip(const std::string& zip_path) {
    std::ifstream ifs(zip_path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        throw std::runtime_error("cannot open zip: " + zip_path);
    }
    const std::streamsize file_size = ifs.tellg();
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> zip_buf(static_cast<std::size_t>(file_size));
    if (!ifs.read(reinterpret_cast<char*>(zip_buf.data()), file_size)) {
        throw std::runtime_error("failed reading zip: " + zip_path);
    }

    const auto entries = parse_zip_directory(zip_buf);
    RomSet rom;
    rom.zip_path = zip_path;

    auto internal = extract_entry(zip_buf, entries, "orleg2_101cn/xyj2_cn.igs036", kInternalRomSize, 0xbcce7641u);
    std::memcpy(rom.internal_rom.data(), internal.data(), kInternalRomSize);

    auto prog = extract_entry(zip_buf, entries, "ol2_v104fa.u7", 0x800000u, 0x7c24a4f5u);
    std::fill(rom.mainrom_encrypted.begin(), rom.mainrom_encrypted.end(), 0);
    std::memcpy(rom.mainrom_encrypted.data(), prog.data(), prog.size());

    auto nvram = extract_entry(zip_buf, entries, "xyj2_nvram", kDefaultSramSize, 0xccccc71cu);
    std::memcpy(rom.default_sram.data(), nvram.data(), kDefaultSramSize);

    return rom;
}

void ensure_rom_decrypted(RomSet& roms, const uint8_t key_table[256]) {
    std::lock_guard<std::mutex> lock(*roms.decrypt_mutex);
    if (roms.has_decrypted) {
        return;
    }
    std::memcpy(roms.mainrom_decrypted.data(), roms.mainrom_encrypted.data(), kMainRomSize);
    Igs036Decryptor decryptor(key_table);
    decryptor.decrypt_rom(
        reinterpret_cast<uint16_t*>(roms.mainrom_decrypted.data()),
        static_cast<int>(kMainRomSize),
        0
    );
    roms.has_decrypted = true;
}

namespace {

constexpr std::array<uint8_t, 256> make_bitrev8() {
    std::array<uint8_t, 256> t{};
    for (int i = 0; i < 256; ++i) {
        uint8_t x = static_cast<uint8_t>(i);
        uint8_t r = 0;
        for (int b = 0; b < 8; ++b) {
            r = static_cast<uint8_t>((r << 1) | (x & 1u));
            x >>= 1;
        }
        t[static_cast<std::size_t>(i)] = r;
    }
    return t;
}

constexpr auto kBitRev8 = make_bitrev8();

inline uint16_t bitrev_each_byte16(uint16_t v) {
    return static_cast<uint16_t>((static_cast<uint16_t>(kBitRev8[v >> 8]) << 8) | kBitRev8[v & 0xFFu]);
}

void interleave_word32(const std::vector<uint8_t>& low, const std::vector<uint8_t>& high, std::vector<uint8_t>& dst) {
    const std::size_t words = low.size() / 2;
    dst.resize(low.size() + high.size());
    for (std::size_t k = 0; k < words; ++k) {
        dst[4 * k + 0] = low[2 * k + 0];
        dst[4 * k + 1] = low[2 * k + 1];
        dst[4 * k + 2] = high[2 * k + 0];
        dst[4 * k + 3] = high[2 * k + 1];
    }
}

void decode_sprites_mask(std::vector<uint8_t>& buf) {
    auto* rom = reinterpret_cast<uint16_t*>(buf.data());
    const std::size_t count = buf.size() / 2;
    // iga_u12_decode (even u16 indices)
    for (std::size_t i = 0; i < count; i += 2) {
        const std::size_t a = i >> 1;
        uint16_t x = 0;
        if (a & 0x000001u) x ^= 0x9004u;
        if (a & 0x000002u) x ^= 0x0028u;
        if (a & 0x000004u) x ^= 0x0182u;
        if (a & 0x000008u) x ^= 0x0010u;
        if (a & 0x000010u) x ^= 0x2040u;
        if (a & 0x000020u) x ^= 0x0801u;
        if (a & 0x000100u) x ^= 0x4000u;
        if (a & 0x000200u) x ^= 0x0600u;
        rom[i] = bitrev_each_byte16(static_cast<uint16_t>(rom[i] ^ x));
    }
    // iga_u16_decode (odd u16 indices)
    for (std::size_t i = 1; i < count; i += 2) {
        const std::size_t a = i >> 1;
        uint16_t x = 0;
        if (a & 0x000001u) x ^= 0x0010u;
        if (a & 0x000002u) x ^= 0x2004u;
        if (a & 0x000004u) x ^= 0x0801u;
        if (a & 0x000008u) x ^= 0x0300u;
        if (a & 0x000010u) x ^= 0x0080u;
        if (a & 0x000020u) x ^= 0x0020u;
        if (a & 0x000040u) x ^= 0x4008u;
        if (a & 0x000080u) x ^= 0x1002u;
        if (a & 0x000100u) x ^= 0x0400u;
        if (a & 0x000200u) x ^= 0x0040u;
        if (a & 0x000400u) x ^= 0x8000u;
        rom[i] = bitrev_each_byte16(static_cast<uint16_t>(rom[i] ^ x));
    }
}

void decode_sprites_colour(std::vector<uint8_t>& buf) {
    auto* rom = reinterpret_cast<uint16_t*>(buf.data());
    const std::size_t count = buf.size() / 2;
    for (std::size_t i = 0; i < count; ++i) {
        const uint16_t v = rom[i];
        rom[i] = static_cast<uint16_t>((v & 0xF8C7u) | ((v & 0x0700u) >> 5) | ((v & 0x0038u) << 5));
    }
    for (uint8_t& b : buf) {
        b &= 0x3Fu;
    }
}

}  // namespace

void ensure_gfx_loaded(RomSet& roms) {
    std::lock_guard<std::mutex> lock(*roms.decrypt_mutex);
    if (roms.gfx_loaded) {
        return;
    }
    if (roms.zip_path.empty()) {
        throw std::runtime_error("RomSet::zip_path is empty; cannot load GFX ROMs");
    }

    std::ifstream ifs(roms.zip_path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        throw std::runtime_error("cannot open zip for GFX ROMs: " + roms.zip_path);
    }
    const std::streamsize file_size = ifs.tellg();
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> zip_buf(static_cast<std::size_t>(file_size));
    if (!ifs.read(reinterpret_cast<char*>(zip_buf.data()), file_size)) {
        throw std::runtime_error("failed reading zip for GFX ROMs: " + roms.zip_path);
    }
    const auto entries = parse_zip_directory(zip_buf);

    roms.tiles_rom = extract_entry(zip_buf, entries, "ig-a_text.u4", kTilesRomSize, 0xfa444c32u);

    {
        auto bgl = extract_entry(zip_buf, entries, "ig-a_bgl.u35", 0x800000u, 0x083a8315u);
        auto bgh = extract_entry(zip_buf, entries, "ig-a_bgh.u36", 0x800000u, 0xe197221du);
        interleave_word32(bgl, bgh, roms.bgtile_rom);
        for (uint8_t& b : roms.bgtile_rom) {
            b &= 0x7Fu;
        }
    }

    {
        auto bml = extract_entry(zip_buf, entries, "ig-a_bml.u12", 0x1000000u, 0x113a331cu);
        auto bmh = extract_entry(zip_buf, entries, "ig-a_bmh.u16", 0x1000000u, 0xfbf411c8u);
        interleave_word32(bml, bmh, roms.sprites_mask_rom);
        decode_sprites_mask(roms.sprites_mask_rom);
    }

    {
        auto cgl = extract_entry(zip_buf, entries, "ig-a_cgl.u18", 0x2000000u, 0x43501fa6u);
        auto cgh = extract_entry(zip_buf, entries, "ig-a_cgh.u26", 0x2000000u, 0x7051d020u);
        interleave_word32(cgl, cgh, roms.sprites_colour_rom);
        decode_sprites_colour(roms.sprites_colour_rom);
    }

    roms.gfx_loaded = true;
}

}  // namespace pgm2
