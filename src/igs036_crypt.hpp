// license:BSD-3-Clause
// copyright-holders:Andreas Naive, David Haywood
// Standalone port from MAME 0.264 src/mame/igs/igs036crypt.h
#pragma once

#include <cstdint>

namespace pgm2 {

class Igs036Decryptor {
public:
    explicit Igs036Decryptor(const uint8_t* game_key);

    void decrypt_rom(uint16_t* rom, int byte_size, int word_offset = 0) const;
    uint16_t decrypt(uint16_t cipherword, int word_address) const;
    uint16_t deobfuscate(uint16_t cipherword, int word_address) const;

private:
    const uint8_t* key_;

    static int (*rot_enabling_[16][4])(int);
    static int (*rot_direction_[4][8])(int);
    static const uint32_t triggers_[16][2];

    int rotation(int address) const;
    static uint16_t rol(uint16_t num, int shift);
    static int rot_enabled(int address, const int* group);
    static int rot_group(int address, const int* group);
};

}  // namespace pgm2
