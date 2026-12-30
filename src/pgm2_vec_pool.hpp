// license:BSD-3-Clause
// copyright-holders:leoric
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "orleg2_bridge.hpp"
#include "pgm2_machine.hpp"
#include "rom_loader.hpp"

namespace pgm2 {

// Persistent hybrid spin-then-park thread pool owning N Orleg2Bridge instances
// sharing one RomSet, one SnapshotCache, and one Pgm2JitRuntime per worker thread.
class Pgm2VecPool {
public:
    Pgm2VecPool(std::shared_ptr<RomSet> roms, const std::string& state_dir, int num_envs, int num_threads);
    ~Pgm2VecPool();

    Pgm2VecPool(const Pgm2VecPool&) = delete;
    Pgm2VecPool& operator=(const Pgm2VecPool&) = delete;

    int num_envs() const { return static_cast<int>(envs_.size()); }
    int num_threads() const { return num_threads_; }

    void set_vision_enabled(bool enabled);

    void load_batch(
        const std::vector<std::string>& slots,
        const std::vector<int>& warmups,
        uint8_t* out_obs_buf,
        uint8_t* out_vis_buf = nullptr
    );
    void load_one(int env_idx, const std::string& slot, int warmup, uint8_t* out_obs);
    void save_one(int env_idx, const std::string& slot, bool persist_to_disk, uint8_t* out_obs);
    void step_batch(
        const uint8_t* actions,
        int repeat_frames,
        uint8_t* out_obs_buf,
        uint8_t* out_vis_buf = nullptr
    );
    void step_subset(
        const int* env_indices,
        const uint8_t* actions,
        int count,
        int repeat_frames,
        uint8_t* out_obs_buf,
        uint8_t* out_vis_buf = nullptr
    );
    void step_one(int env_idx, uint8_t action, int repeat_frames, uint8_t* out_obs);
    void step_raw_one(int env_idx, uint8_t bitmask, int repeat_frames, bool cancel_macro, uint8_t* out_obs);
    void set_hp_mp_one(int env_idx, int hp, int mp_orbs_plus_1, uint8_t* out_obs);
    void render_vision_one(int env_idx, uint8_t* out_rgb_chw);
    void render_bgra_one(int env_idx, uint8_t* out_bgra);

    Orleg2Bridge& env(int idx);
    const Orleg2Bridge& env(int idx) const;

private:
    void run_parallel(int task_count, const std::function<void(int task_idx, int thread_idx)>& fn);
    void worker_loop(int worker_id);
    void check_idx(int env_idx) const;

    std::shared_ptr<RomSet> roms_;
    std::shared_ptr<SnapshotCache> cache_;
    // Declared before envs_ so envs_ are destroyed (and cleanly unbound) before runtimes_.
    std::vector<std::unique_ptr<Pgm2JitRuntime>> runtimes_;
    std::vector<std::unique_ptr<Orleg2Bridge>> envs_;
    int num_threads_ = 1;

    std::vector<std::thread> workers_;
    std::mutex mu_;
    std::condition_variable cv_start_;

    alignas(64) std::atomic<uint64_t> gen_{0};
    alignas(64) std::atomic<int> next_idx_{0};
    alignas(64) std::atomic<int> remaining_workers_{0};
    alignas(64) std::atomic<int> parked_workers_{0};
    alignas(64) std::atomic<bool> stop_{false};

    int current_task_count_ = 0;
    const std::function<void(int, int)>* current_fn_ = nullptr;
    std::mutex err_mu_;
    std::exception_ptr first_error_;
};

}  // namespace pgm2
