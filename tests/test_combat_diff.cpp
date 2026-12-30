// license:BSD-3-Clause
// copyright-holders:leoric

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "orleg2_bridge.hpp"
#include "pgm2_vec_pool.hpp"
#include "rom_loader.hpp"

namespace {

inline int16_t rd_i16(const uint8_t* p, std::size_t off) {
    int16_t v = 0;
    std::memcpy(&v, p + off, sizeof(v));
    return v;
}

inline int32_t rd_i32(const uint8_t* p, std::size_t off) {
    int32_t v = 0;
    std::memcpy(&v, p + off, sizeof(v));
    return v;
}

inline uint16_t rd_u16(const uint8_t* p, std::size_t off) {
    uint16_t v = 0;
    std::memcpy(&v, p + off, sizeof(v));
    return v;
}

inline uint32_t rd_u32(const uint8_t* p, std::size_t off) {
    uint32_t v = 0;
    std::memcpy(&v, p + off, sizeof(v));
    return v;
}

// Deterministic 250-step (1,000-frame) combat sequence covering movement, attacks,
// jumps, specials (17..21), cancelable combos (24..25), guard (27), and neutral frames.
std::vector<uint8_t> make_combat_actions(int count) {
    static constexpr uint8_t kPattern[] = {
        4, 4, 4, 9, 9, 0, 10, 4, 24, 0, 0, 0, 0, 0, 0, 17, 0, 0, 0, 27,
        0, 0, 3, 1, 9, 9, 18, 0, 0, 0, 2, 4, 12, 0, 0, 14, 0, 0, 19, 0,
        0, 0, 20, 0, 25, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 21, 0, 0, 8, 6,
        11, 0, 9, 10, 5, 7, 4, 9, 24, 24, 0, 27, 0, 3, 9, 17, 0, 0, 4, 9,
    };
    std::vector<uint8_t> out;
    out.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        out.push_back(kPattern[i % (sizeof(kPattern) / sizeof(kPattern[0]))]);
    }
    return out;
}

void print_obs_line(int step_idx, const uint8_t obs[pgm2::kObsPacketBytes]) {
    const uint32_t tick = rd_u32(obs, 4);
    const int32_t wx = rd_i32(obs, 8);
    const int32_t ly = rd_i32(obs, 12);
    const int32_t hz = rd_i32(obs, 16);
    const int32_t cam = rd_i32(obs, 20);
    const uint32_t anim = rd_u32(obs, 24);
    const int16_t hp = rd_i16(obs, 28);
    const int16_t mhp = rd_i16(obs, 30);
    const uint16_t fc = rd_u16(obs, 36);
    const uint16_t st = rd_u16(obs, 38);
    const uint16_t mp = rd_u16(obs, 42);
    const uint16_t orbs = rd_u16(obs, 44);
    const uint16_t act = rd_u16(obs, 62);

    const std::size_t e0 = 72;
    const int16_t e0x = rd_i16(obs, e0 + 0);
    const int16_t e0y = rd_i16(obs, e0 + 2);
    const int16_t e0hp = rd_i16(obs, e0 + 6);
    const uint16_t e0st = rd_u16(obs, e0 + 12);
    const uint16_t e0act = rd_u16(obs, e0 + 16);

    int proj_nz = 0;
    for (int k = 0; k < 8; ++k) {
        if (rd_u16(obs, 72 + 12 * 24 + k * 16 + 10) != 0u) {
            ++proj_nz;
        }
    }

    std::printf(
        "STEP %d tick=%u wx=%d ly=%d hz=%d cam=%d hp=%d mhp=%d fc=%u st=%u mp=%u orbs=%u act=%u anim=0x%08x e0=(%d,%d,%d,%u,%u) proj=%d\n",
        step_idx, tick, wx, ly, hz, cam, hp, mhp, fc, st, mp, orbs, act, anim, e0x, e0y, e0hp, e0st, e0act, proj_nz
    );
}

int run_trace(const std::string& zip_path, const std::string& state_dir, const std::string& slot, int steps, int warmup) {
    auto roms = std::make_shared<pgm2::RomSet>(pgm2::load_orleg2_104cn_from_zip(zip_path));
    auto cache = std::make_shared<pgm2::SnapshotCache>(roms, state_dir);
    pgm2::Orleg2Bridge bridge(roms, cache);

    uint8_t obs[pgm2::kObsPacketBytes]{};
    bridge.load_state(slot, warmup, obs);
    print_obs_line(0, obs);

    const auto actions = make_combat_actions(steps);
    for (int i = 0; i < steps; ++i) {
        bridge.step(actions[static_cast<std::size_t>(i)], 4, obs);
        print_obs_line(i + 1, obs);
        if (bridge.machine().unexpected_exceptions() != 0 ||
            bridge.machine().interpreter_fallbacks() != 0) {
            std::fprintf(
                stderr,
                "FAIL: exception=%llu fallback=%llu last_pc=0x%08x last_code=%d\n",
                static_cast<unsigned long long>(bridge.machine().unexpected_exceptions()),
                static_cast<unsigned long long>(bridge.machine().interpreter_fallbacks()),
                bridge.machine().last_exception_pc(),
                bridge.machine().last_exception_code()
            );
            return 1;
        }
    }
    return 0;
}

int run_bench(const std::string& zip_path, const std::string& state_dir, const std::string& slot, int steps) {
    using clock = std::chrono::steady_clock;

    auto roms = std::make_shared<pgm2::RomSet>(pgm2::load_orleg2_104cn_from_zip(zip_path));
    auto cache = std::make_shared<pgm2::SnapshotCache>(roms, state_dir);

    const auto t_sta0 = clock::now();
    auto snap = cache->get_or_load(slot);
    const auto t_sta1 = clock::now();
    const double cold_sta_ms = std::chrono::duration<double, std::milli>(t_sta1 - t_sta0).count();

    pgm2::Orleg2Bridge single(roms, cache);
    uint8_t obs[pgm2::kObsPacketBytes]{};
    single.load_state(slot, 0, obs);

    // Cached load_snapshot latency (200 resets)
    constexpr int kResets = 200;
    const auto t_rst0 = clock::now();
    for (int i = 0; i < kResets; ++i) {
        single.machine().load_snapshot(*snap);
    }
    const auto t_rst1 = clock::now();
    const double reset_ms = std::chrono::duration<double, std::milli>(t_rst1 - t_rst0).count() / kResets;

    std::printf(
        "LOAD cold_sta_with_decrypt=%.2f ms, cached_load_snapshot_avg=%.4f ms (sizeof=%zu bytes)\n",
        cold_sta_ms, reset_ms, sizeof(pgm2::Pgm2MachineState)
    );
    print_obs_line(0, obs);

    // Verify single-env diagnostics during active combat
    const auto actions = make_combat_actions(steps);
    for (int i = 0; i < steps; ++i) {
        single.step(actions[static_cast<std::size_t>(i)], 4, obs);
    }
    if (single.machine().unexpected_exceptions() != 0 ||
        single.machine().interpreter_fallbacks() != 0) {
        std::fprintf(
            stderr,
            "FAIL: single combat exc=%llu fallback=%llu last_pc=0x%08x last_code=%d\n",
            static_cast<unsigned long long>(single.machine().unexpected_exceptions()),
            static_cast<unsigned long long>(single.machine().interpreter_fallbacks()),
            single.machine().last_exception_pc(),
            single.machine().last_exception_code()
        );
        return 1;
    }
    std::printf(
        "DIAG steps=%d speedup_skips=%llu exc=%llu fallback=%llu priv_traps=%llu jit_runs=%llu range_inv=%llu\n",
        steps,
        static_cast<unsigned long long>(single.machine().speedup_skips()),
        static_cast<unsigned long long>(single.machine().unexpected_exceptions()),
        static_cast<unsigned long long>(single.machine().interpreter_fallbacks()),
        static_cast<unsigned long long>(single.machine().priv_traps()),
        static_cast<unsigned long long>(single.machine().jit_runs()),
        static_cast<unsigned long long>(single.machine().range_invalidates())
    );

    // Multi-thread active combat benchmark
    struct BenchCfg {
        int num_envs;
        int num_threads;
    };
    for (BenchCfg cfg : {BenchCfg{1, 1}, BenchCfg{4, 4}, BenchCfg{8, 8}, BenchCfg{12, 12}, BenchCfg{16, 8}}) {
        const int num_envs = cfg.num_envs;
        const int threads = cfg.num_threads;
        pgm2::Pgm2VecPool pool(roms, state_dir, num_envs, threads);
        std::vector<std::string> slots(static_cast<std::size_t>(num_envs), slot);
        std::vector<int> warmups(static_cast<std::size_t>(num_envs), 0);
        std::vector<uint8_t> obs_buf(static_cast<std::size_t>(num_envs) * pgm2::kObsPacketBytes, 0);
        std::vector<uint8_t> act_buf(static_cast<std::size_t>(num_envs), 0);

        pool.load_batch(slots, warmups, obs_buf.data());
        // Warmup 100 steps to eliminate cold Dynarmic JIT compilation from timing window
        for (int s = 0; s < 100; ++s) {
            for (int e = 0; e < num_envs; ++e) {
                act_buf[static_cast<std::size_t>(e)] = actions[static_cast<std::size_t>((s + e) % steps)];
            }
            pool.step_batch(act_buf.data(), 4, obs_buf.data());
        }
        pool.load_batch(slots, warmups, obs_buf.data());

        const auto t0 = clock::now();
        int reloads = 0;
        for (int s = 0; s < steps; ++s) {
            for (int e = 0; e < num_envs; ++e) {
                act_buf[static_cast<std::size_t>(e)] = actions[static_cast<std::size_t>((s + e * 7) % steps)];
            }
            pool.step_batch(act_buf.data(), 4, obs_buf.data());
            for (int e = 0; e < num_envs; ++e) {
                const uint8_t* o = obs_buf.data() + static_cast<std::size_t>(e) * pgm2::kObsPacketBytes;
                const int16_t hp = rd_i16(o, 28);
                const uint16_t st = rd_u16(o, 38);
                if (hp <= 0 || (st != 1u && st != 2u)) {
                    pool.load_one(e, slot, 0, const_cast<uint8_t*>(o));
                    ++reloads;
                }
            }
        }
        const auto t1 = clock::now();
        const double sec = std::chrono::duration<double>(t1 - t0).count();
        const double total_steps = static_cast<double>(steps) * num_envs;
        std::printf(
            "BENCH envs=%2d threads=%2d total_steps=%5d elapsed=%.3fs step/s=%.1f fps=%.1f reloads=%d\n",
            num_envs, threads, static_cast<int>(total_steps), sec, total_steps / sec, (total_steps * 4.0) / sec, reloads
        );

        for (int e = 0; e < num_envs; ++e) {
            const auto& m = pool.env(e).machine();
            if (m.unexpected_exceptions() != 0 || m.interpreter_fallbacks() != 0) {
                std::fprintf(
                    stderr,
                    "FAIL: env %d exc=%llu fallback=%llu last_pc=0x%08x\n",
                    e,
                    static_cast<unsigned long long>(m.unexpected_exceptions()),
                    static_cast<unsigned long long>(m.interpreter_fallbacks()),
                    m.last_exception_pc()
                );
                return 1;
            }
        }
    }

    std::printf("PASS: test_m4_combat_diff bench\n");
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 6) {
        std::fprintf(
            stderr,
            "Usage:\n"
            "  %s <orleg2.zip> <state_dir> --trace <slot> <steps> <warmup>\n"
            "  %s <orleg2.zip> <state_dir> --bench <slot> <steps>\n",
            argv[0], argv[0]
        );
        return 2;
    }

    const std::string zip_path = argv[1];
    const std::string state_dir = argv[2];
    const std::string mode = argv[3];
    const std::string slot = argv[4];
    const int steps = std::atoi(argv[5]);

    try {
        if (mode == "--trace") {
            const int warmup = (argc >= 7) ? std::atoi(argv[6]) : 0;
            return run_trace(zip_path, state_dir, slot, steps, warmup);
        }
        if (mode == "--bench") {
            return run_bench(zip_path, state_dir, slot, steps);
        }
        std::fprintf(stderr, "Unknown mode: %s\n", mode.c_str());
        return 2;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "ERROR: %s\n", e.what());
        return 1;
    }
}
