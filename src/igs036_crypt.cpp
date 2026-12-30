// license:BSD-3-Clause
// copyright-holders:Andreas Naive, David Haywood
// Standalone port from MAME 0.264 src/mame/igs/igs036crypt.cpp

#include "igs036_crypt.hpp"

namespace pgm2 {

namespace {

constexpr inline int bit(int value, int n) {
    return (value >> n) & 1;
}

constexpr inline uint16_t bitswap16(
    uint16_t val,
    int b15, int b14, int b13, int b12,
    int b11, int b10, int b9,  int b8,
    int b7,  int b6,  int b5,  int b4,
    int b3,  int b2,  int b1,  int b0
) {
    return static_cast<uint16_t>(
        (bit(val, b15) << 15) | (bit(val, b14) << 14) | (bit(val, b13) << 13) | (bit(val, b12) << 12) |
        (bit(val, b11) << 11) | (bit(val, b10) << 10) | (bit(val, b9)  << 9)  | (bit(val, b8)  << 8)  |
        (bit(val, b7)  << 7)  | (bit(val, b6)  << 6)  | (bit(val, b5)  << 5)  | (bit(val, b4)  << 4)  |
        (bit(val, b3)  << 3)  | (bit(val, b2)  << 2)  | (bit(val, b1)  << 1)  | (bit(val, b0)  << 0)
    );
}

int unknown(int) { return 0; }
int c_zero(int)  { return 0; }
int c_one(int)   { return 1; }
int bit_3(int a)   { return bit(a, 3); }
int bit_4(int a)   { return bit(a, 4); }
int bit_7(int a)   { return bit(a, 7); }
int not_3(int a)   { return bit(a, 3) ^ 1; }
int not_4(int a)   { return bit(a, 4) ^ 1; }
int not_7(int a)   { return bit(a, 7) ^ 1; }
int xor_37(int a)  { return bit(a, 3) ^ bit(a, 7); }
int xnor_37(int a) { return bit(a, 3) ^ bit(a, 7) ^ 1; }
int xor_47(int a)  { return bit(a, 4) ^ bit(a, 7); }
int xnor_47(int a) { return bit(a, 4) ^ bit(a, 7) ^ 1; }
int nor_34(int a)  { return (bit(a, 3) | bit(a, 4)) ^ 1; }
int impl_43(int a) { return bit(a, 3) || (bit(a, 4) ^ 1); }

}  // namespace

const uint32_t Igs036Decryptor::triggers_[16][2] = {
    {0x000101, 0x000001}, {0x000802, 0x000800}, {0x000204, 0x000004}, {0x000408, 0x000408},
    {0x010010, 0x000010}, {0x020020, 0x000020}, {0x040040, 0x000040}, {0x080080, 0x080080},
    {0x100100, 0x000100}, {0x200200, 0x200000}, {0x400400, 0x400000}, {0x800801, 0x000001},
    {0x001004, 0x001000}, {0x002010, 0x002000}, {0x004040, 0x000040}, {0x008100, 0x008100}
};

int (*Igs036Decryptor::rot_enabling_[16][4])(int) = {
    {bit_3,   not_3,  bit_3,   not_3},
    {bit_3,   not_3,  bit_3,   not_3},
    {bit_4,   bit_4,  bit_4,   bit_4},
    {bit_4,   not_4,  bit_4,   not_4},
    {bit_3,   bit_3,  bit_3,   bit_3},
    {nor_34,  bit_7,  bit_7,   c_zero},
    {c_zero,  c_one,  c_zero,  c_one},
    {impl_43, xor_37, xnor_37, not_3},
    {bit_3,   bit_3,  not_3,   not_3},
    {bit_4,   bit_4,  not_4,   not_4},
    {c_zero,  c_zero, c_zero,  c_zero},
    {nor_34,  bit_7,  not_7,   c_one},
    {bit_3,   not_3,  bit_3,   not_3},
    {c_zero,  c_one,  c_one,   c_zero},
    {bit_4,   not_4,  bit_4,   not_4},
    {unknown, unknown, unknown, unknown},
};

int (*Igs036Decryptor::rot_direction_[4][8])(int) = {
    {bit_3,  xor_37, xnor_37, not_3,  bit_3,  xor_37, xnor_37, not_3},
    {c_zero, not_7,  not_7,   c_zero, c_zero, not_7,  not_7,   c_zero},
    {bit_4,  xor_47, xnor_47, not_4,  bit_4,  xor_47, xnor_47, not_4},
    {bit_3,  not_7,  bit_7,   c_zero, c_one,  not_7,  bit_7,   c_zero},
};

Igs036Decryptor::Igs036Decryptor(const uint8_t* game_key) : key_(game_key) {}

void Igs036Decryptor::decrypt_rom(uint16_t* rom, int byte_size, int word_offset) const {
    const int count = byte_size / 2;
    for (int i = 0; i < count; ++i) {
        rom[i] = decrypt(rom[i], i + word_offset);
    }
}

uint16_t Igs036Decryptor::decrypt(uint16_t cipherword, int word_address) const {
    int aux = deobfuscate(cipherword, word_address);

    const uint8_t kbyte = key_[word_address & 0xff];
    for (int i = 0; i < 16; ++i) {
        if ((static_cast<uint32_t>(word_address) & triggers_[i][0]) == triggers_[i][1]) {
            aux ^= bit(kbyte, i & 7) << i;
        } else {
            aux ^= bit(0x1a3a, i) << i;
        }
    }

    return static_cast<uint16_t>(aux);
}

uint16_t Igs036Decryptor::deobfuscate(uint16_t cipherword, int word_address) const {
    const int shift = rotation(word_address);
    const uint16_t rotated = rol(cipherword, shift);
    return bitswap16(rotated, 10, 9, 8, 7, 0, 15, 6, 5, 14, 13, 4, 3, 12, 11, 2, 1);
}

int Igs036Decryptor::rotation(int address) const {
    static constexpr int group15[] = {15, 11, 7, 5};
    static constexpr int group14[] = {14, 9, 3, 2};
    static constexpr int group13[] = {13, 10, 6, 1};
    static constexpr int group12[] = {12, 8, 4, 0};

    const int enabled0 = rot_enabled(address, group15);
    int rot = enabled0 * rot_group(address, group15) * 9;

    const int enabled1 = enabled0 ^ rot_enabled(address, group14);
    rot += enabled1 * rot_group(address, group14) * 1;

    const int enabled2 = enabled0 ^ rot_enabled(address, group13);
    rot += enabled2 * rot_group(address, group13) * 2;

    const int enabled3 = enabled0 ^ rot_enabled(address, group12);
    rot += enabled3 * rot_group(address, group12) * 4;

    int rot2 = 4 * bit(address, 0);
    rot2 += 1 * bit(address, 4) * (bit(address, 0) * 2 - 1);
    rot2 += 4 * bit(address, 3) * (bit(address, 0) * 2 - 1);
    rot2 *= (bit(address, 7) | (bit(address, 0) ^ bit(address, 1) ^ 1)) * 2 - 1;
    rot2 += 2 * ((bit(address, 0) ^ bit(address, 1)) & (bit(address, 7) ^ 1));

    return (rot + rot2) & 0xf;
}

int Igs036Decryptor::rot_enabled(int address, const int* group) {
    int enabled = 0;
    for (int j = 0; j < 4; ++j) {
        if (bit(address, 8 + group[j])) {
            const int aux = address ^ (0x1b * bit(address, 2));
            enabled = rot_enabling_[group[j]][aux & 3](aux);
            break;
        }
    }
    return enabled;
}

int Igs036Decryptor::rot_group(int address, const int* group) {
    const int aux = rot_direction_[group[0] & 3][address & 7](address);
    return (aux * 2) - 1;
}

uint16_t Igs036Decryptor::rol(uint16_t num, int shift) {
    if (shift == 0) {
        return num;
    }
    return static_cast<uint16_t>((num << shift) | (num >> (16 - shift)));
}

}  // namespace pgm2
