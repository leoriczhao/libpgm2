// license:BSD-3-Clause
// copyright-holders:leoric

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "pgm2_machine.hpp"
#include "rom_loader.hpp"

namespace {

inline uint16_t rd_u16(const pgm2::Pgm2MachineState& s, uint32_t off) {
    uint16_t v = 0;
    std::memcpy(&v, s.mainram.data() + off, sizeof(v));
    return v;
}

inline int16_t rd_i16(const pgm2::Pgm2MachineState& s, uint32_t off) {
    int16_t v = 0;
    std::memcpy(&v, s.mainram.data() + off, sizeof(v));
    return v;
}

inline uint32_t rd_u32(const pgm2::Pgm2MachineState& s, uint32_t off) {
    uint32_t v = 0;
    std::memcpy(&v, s.mainram.data() + off, sizeof(v));
    return v;
}

std::size_t count_nonzero(const uint8_t* p, std::size_t n) {
    std::size_t c = 0;
    for (std::size_t i = 0; i < n; ++i) {
        if (p[i] != 0) ++c;
    }
    return c;
}

void dump_status(const char* label, const pgm2::Pgm2Machine& m) {
    const auto& s = m.state();
    std::cout << label
              << " pc=0x" << std::hex << std::setfill('0') << std::setw(8) << m.pc()
              << " cpsr=0x" << std::setw(8) << m.cpsr()
              << std::dec
              << " dec=" << (s.has_decrypted ? 1 : 0)
              << " vbl=" << s.cpu.vblank_count
              << " irq=" << s.cpu.irq_count
              << " priv=" << m.priv_traps()
              << " skip=" << m.speedup_skips()
              << " clr=" << m.cache_clears()
              << " inv=" << m.range_invalidates()
              << " runs=" << m.jit_runs()
              << " avg_kcyc=" << (m.speedup_skips() ? (m.executed_cycles_before_skip() / m.speedup_skips() / 1000) : 0)
              << " cbr=" << m.cb_r8()
              << " cbw=" << m.cb_w8()
              << " fg_nz=" << count_nonzero(s.fg_videoram.data(), s.fg_videoram.size())
              << " sp_nz=" << count_nonzero(s.sp_videoram.data(), s.sp_videoram.size())
              << " bg_nz=" << count_nonzero(s.bg_videoram.data(), s.bg_videoram.size())
              << " tick=" << rd_u32(s, 0x056BDCu)
              << " st=" << rd_u16(s, 0x056C9Eu)
              << " stg=" << rd_u16(s, 0x05F7BEu)
              << " sub=" << rd_u16(s, 0x05F76Au)
              << " cam=" << rd_i16(s, 0x02003Cu)
              << " hp=" << rd_u16(s, 0x056C40u)
              << " cid=" << rd_u16(s, 0x056CD4u)
              << "\n";
}

void dump_fg_text_sample(const pgm2::Pgm2MachineState& s) {
    std::cout << "  FG ASCII rows (tile & 0xff):\n";
    for (int row = 0; row < 28; ++row) {
        std::string line;
        bool any = false;
        for (int col = 0; col < 56; ++col) {
            const uint32_t off = static_cast<uint32_t>((row * 64 + col) * 4);
            if (off + 4 > s.fg_videoram.size()) break;
            const uint32_t entry = static_cast<uint32_t>(s.fg_videoram[off]) |
                                   (static_cast<uint32_t>(s.fg_videoram[off + 1]) << 8) |
                                   (static_cast<uint32_t>(s.fg_videoram[off + 2]) << 16);
            const uint32_t ch = entry & 0xFFu;
            if (ch >= 0x20u && ch <= 0x7Eu) {
                line.push_back(static_cast<char>(ch));
                if (ch != ' ') any = true;
            } else {
                line.push_back(' ');
            }
        }
        if (any) {
            std::cout << "    r" << std::setw(2) << std::setfill('0') << row << ": " << line << "\n";
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    std::string zip_path;
    if (argc > 1) {
        zip_path = argv[1];
    } else if (const char* env_zip = std::getenv("LIBPGM2_ROM_ZIP")) {
        zip_path = env_zip;
    } else {
        std::cerr << "Usage: " << argv[0] << " <path/to/orleg2.zip> [boot_frames=900] [run_bench=1]\n"
                  << "   or set LIBPGM2_ROM_ZIP.\n";
        return 2;
    }

    const int boot_frames = (argc > 2) ? std::stoi(argv[2]) : 900;
    const bool run_bench = (argc > 3) ? (std::stoi(argv[3]) != 0) : true;

    std::cout << "sizeof(Pgm2MachineState) = " << sizeof(pgm2::Pgm2MachineState)
              << " bytes (" << std::fixed << std::setprecision(2)
              << (static_cast<double>(sizeof(pgm2::Pgm2MachineState)) / (1024.0 * 1024.0)) << " MB)\n";

    auto roms = std::make_shared<pgm2::RomSet>(pgm2::load_orleg2_104cn_from_zip(zip_path));
    pgm2::Pgm2Machine m(roms);

    const auto boot_t0 = std::chrono::steady_clock::now();
    for (int f = 1; f <= boot_frames; ++f) {
        bool coin = (f >= 650 && f < 660);
        bool start = (f >= 720 && f < 730) || (f >= 820 && f < 830);
        uint8_t p1 = (f >= 840 && f < 850) ? 16u : 0u;  // A button
        m.set_p1_input(p1, start, coin);
        m.step_frame();

        if (m.unexpected_exceptions() != 0 || m.interpreter_fallbacks() != 0) {
            std::cerr << "ABORT at frame " << f
                      << " ex=" << m.unexpected_exceptions()
                      << " fb=" << m.interpreter_fallbacks()
                      << " code=" << m.last_exception_code()
                      << " pc=0x" << std::hex << m.last_exception_pc() << std::dec << "\n";
            dump_status("[FAIL]", m);
            return 1;
        }

        if (f == 1 || f == 10 || f == 30 || f == 60 || f == 120 ||
            f == 240 || f == 360 || f == 480 || f == 600 ||
            f == 750 || f == boot_frames) {
            std::string tag = "[F" + std::to_string(f) + "]";
            dump_status(tag.c_str(), m);
        }
    }
    const auto boot_t1 = std::chrono::steady_clock::now();
    const double boot_ms = std::chrono::duration<double, std::milli>(boot_t1 - boot_t0).count();
    std::cout << "Cold boot " << boot_frames << " frames finished in " << boot_ms << " ms ("
              << (boot_frames * 1000.0 / boot_ms) << " fps)\n";
    dump_fg_text_sample(m.state());

    auto snap = std::make_unique<pgm2::Pgm2MachineState>();
    m.save_snapshot(*snap);
    const auto r0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 100; ++i) {
        m.load_snapshot(*snap);
    }
    const auto r1 = std::chrono::steady_clock::now();
    const double reset_ms = std::chrono::duration<double, std::milli>(r1 - r0).count() / 100.0;
    std::cout << "Snapshot load_snapshot() avg reset time: " << std::setprecision(4) << reset_ms << " ms\n";

    if (!run_bench) {
        return 0;
    }

    constexpr int kFramesPerWorker = 4000;
    constexpr int kStepsPerWorker = kFramesPerWorker / 4;
    for (int nthreads : {1, 4, 8, 12}) {
        std::vector<std::unique_ptr<pgm2::Pgm2Machine>> workers;
        workers.reserve(static_cast<std::size_t>(nthreads));
        for (int i = 0; i < nthreads; ++i) {
            auto w = std::make_unique<pgm2::Pgm2Machine>(roms);
            w->load_snapshot(*snap);
            w->step_frames(60);
            w->load_snapshot(*snap);
            workers.push_back(std::move(w));
        }

        std::atomic<bool> failed{false};
        std::vector<std::thread> threads;
        threads.reserve(static_cast<std::size_t>(nthreads));
        const auto bt0 = std::chrono::steady_clock::now();
        for (int i = 0; i < nthreads; ++i) {
            threads.emplace_back([&, i]() {
                workers[static_cast<std::size_t>(i)]->step_frames(kFramesPerWorker);
                if (workers[static_cast<std::size_t>(i)]->unexpected_exceptions() != 0 ||
                    workers[static_cast<std::size_t>(i)]->interpreter_fallbacks() != 0) {
                    failed.store(true);
                }
            });
        }
        for (auto& t : threads) t.join();
        const auto bt1 = std::chrono::steady_clock::now();
        const double sec = std::chrono::duration<double>(bt1 - bt0).count();
        const double total_steps = static_cast<double>(nthreads * kStepsPerWorker);
        const double total_frames = static_cast<double>(nthreads * kFramesPerWorker);
        std::cout << "[BENCH] threads=" << std::setw(2) << nthreads
                  << " | frames/s=" << std::setprecision(1) << (total_frames / sec)
                  << " | step/s(skip=4)=" << (total_steps / sec)
                  << " | wall=" << std::setprecision(3) << sec << "s"
                  << (failed.load() ? " [FAILED]" : " [OK]") << "\n";
        if (failed.load()) return 1;
    }

    return 0;
}
