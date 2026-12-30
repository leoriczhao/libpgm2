// license:BSD-3-Clause
// copyright-holders:leoric

#include "pgm2_vec_pool.hpp"

#include <algorithm>
#include <stdexcept>

namespace pgm2 {

namespace {

inline void cpu_pause() {
#if defined(__x86_64__) || defined(_M_X64)
    __builtin_ia32_pause();
#endif
}

constexpr int kSpinIters = 60000;

}  // namespace

Pgm2VecPool::Pgm2VecPool(
    std::shared_ptr<RomSet> roms, const std::string& state_dir, int num_envs, int num_threads
)
    : roms_(std::move(roms)),
      cache_(std::make_shared<SnapshotCache>(roms_, state_dir)) {
    if (num_envs <= 0) {
        throw std::invalid_argument("num_envs must be > 0");
    }
    if (num_threads <= 0) {
        num_threads = num_envs;
    }
    num_threads_ = std::max(1, std::min(num_threads, num_envs));

    // One Dynarmic JIT + page table per worker thread (thread 0 = caller thread).
    runtimes_.reserve(static_cast<std::size_t>(num_threads_));
    for (int t = 0; t < num_threads_; ++t) {
        runtimes_.push_back(std::make_unique<Pgm2JitRuntime>(roms_));
    }

    // Environments hold only ~0.68 MB state + bus; no per-env JIT or 8 MB page table.
    envs_.reserve(static_cast<std::size_t>(num_envs));
    for (int i = 0; i < num_envs; ++i) {
        envs_.push_back(std::make_unique<Orleg2Bridge>(roms_, cache_, /*create_own_runtime=*/false));
    }

    if (num_threads_ > 1) {
        workers_.reserve(static_cast<std::size_t>(num_threads_ - 1));
        for (int t = 1; t < num_threads_; ++t) {
            workers_.emplace_back([this, t]() { worker_loop(t); });
        }
    }
}

Pgm2VecPool::~Pgm2VecPool() {
    {
        std::lock_guard<std::mutex> lock(mu_);
        stop_.store(true, std::memory_order_seq_cst);
    }
    cv_start_.notify_all();
    for (auto& w : workers_) {
        if (w.joinable()) {
            w.join();
        }
    }
}

void Pgm2VecPool::check_idx(int env_idx) const {
    if (env_idx < 0 || static_cast<std::size_t>(env_idx) >= envs_.size()) {
        throw std::out_of_range("env_idx out of range");
    }
}

Orleg2Bridge& Pgm2VecPool::env(int idx) {
    check_idx(idx);
    return *envs_[static_cast<std::size_t>(idx)];
}

const Orleg2Bridge& Pgm2VecPool::env(int idx) const {
    check_idx(idx);
    return *envs_[static_cast<std::size_t>(idx)];
}

void Pgm2VecPool::worker_loop(int worker_id) {
    uint64_t seen_gen = 0;
    while (true) {
        bool ready = false;
        for (int i = 0; i < kSpinIters; ++i) {
            if (gen_.load(std::memory_order_acquire) != seen_gen ||
                stop_.load(std::memory_order_acquire)) {
                ready = true;
                break;
            }
            cpu_pause();
        }

        if (!ready) {
            std::unique_lock<std::mutex> lock(mu_);
            parked_workers_.fetch_add(1, std::memory_order_seq_cst);
            cv_start_.wait(lock, [&]() {
                return stop_.load(std::memory_order_seq_cst) ||
                       gen_.load(std::memory_order_seq_cst) != seen_gen;
            });
            parked_workers_.fetch_sub(1, std::memory_order_seq_cst);
        }

        if (stop_.load(std::memory_order_seq_cst)) {
            return;
        }

        seen_gen = gen_.load(std::memory_order_acquire);
        const std::function<void(int, int)>* fn = current_fn_;
        const int task_count = current_task_count_;

        try {
            if (worker_id < task_count) {
                (*fn)(worker_id, worker_id);
            }
            while (true) {
                const int idx = next_idx_.fetch_add(1, std::memory_order_relaxed);
                if (idx >= task_count) {
                    break;
                }
                (*fn)(idx, worker_id);
            }
        } catch (...) {
            std::lock_guard<std::mutex> elock(err_mu_);
            if (!first_error_) {
                first_error_ = std::current_exception();
            }
        }

        remaining_workers_.fetch_sub(1, std::memory_order_release);
    }
}

void Pgm2VecPool::run_parallel(int task_count, const std::function<void(int, int)>& fn) {
    if (task_count <= 0) {
        return;
    }
    if (num_threads_ <= 1 || task_count == 1 || workers_.empty()) {
        for (int i = 0; i < task_count; ++i) {
            fn(i, 0);
        }
        return;
    }

    current_fn_ = &fn;
    current_task_count_ = task_count;
    first_error_ = nullptr;
    next_idx_.store(std::min(num_threads_, task_count), std::memory_order_relaxed);
    remaining_workers_.store(static_cast<int>(workers_.size()), std::memory_order_release);

    gen_.fetch_add(1, std::memory_order_seq_cst);
    if (parked_workers_.load(std::memory_order_seq_cst) > 0) {
        std::lock_guard<std::mutex> lock(mu_);
        cv_start_.notify_all();
    }

    try {
        fn(0, 0);
        while (true) {
            const int idx = next_idx_.fetch_add(1, std::memory_order_relaxed);
            if (idx >= task_count) {
                break;
            }
            fn(idx, 0);
        }
    } catch (...) {
        std::lock_guard<std::mutex> elock(err_mu_);
        if (!first_error_) {
            first_error_ = std::current_exception();
        }
    }

    while (remaining_workers_.load(std::memory_order_acquire) > 0) {
        cpu_pause();
    }
    current_fn_ = nullptr;

    if (first_error_) {
        std::exception_ptr err = first_error_;
        first_error_ = nullptr;
        std::rethrow_exception(err);
    }
}

void Pgm2VecPool::set_vision_enabled(bool enabled) {
    if (enabled) {
        ensure_gfx_loaded(*roms_);
    }
    for (auto& e : envs_) {
        e->set_vision_enabled(enabled);
    }
}

void Pgm2VecPool::load_batch(
    const std::vector<std::string>& slots,
    const std::vector<int>& warmups,
    uint8_t* out_obs_buf,
    uint8_t* out_vis_buf
) {
    const int n = num_envs();
    if (static_cast<int>(slots.size()) != n || static_cast<int>(warmups.size()) != n) {
        throw std::invalid_argument("slots/warmups length must equal num_envs");
    }
    // Pre-warm unique slots on main thread once to avoid redundant parallel disk reads
    for (const auto& s : slots) {
        cache_->get_or_load(s);
    }
    run_parallel(n, [&](int i, int tid) {
        auto& env = *envs_[static_cast<std::size_t>(i)];
        auto* rt = runtimes_[static_cast<std::size_t>(tid)].get();
        env.load_state(
            slots[static_cast<std::size_t>(i)],
            warmups[static_cast<std::size_t>(i)],
            out_obs_buf + static_cast<std::size_t>(i) * kObsPacketBytes,
            rt
        );
        if (out_vis_buf) {
            env.render_vision_56x112(out_vis_buf + static_cast<std::size_t>(i) * kVisionRgbBytes);
        }
    });
}

void Pgm2VecPool::load_one(int env_idx, const std::string& slot, int warmup, uint8_t* out_obs) {
    check_idx(env_idx);
    envs_[static_cast<std::size_t>(env_idx)]->load_state(slot, warmup, out_obs, runtimes_[0].get());
}

void Pgm2VecPool::save_one(int env_idx, const std::string& slot, bool persist_to_disk, uint8_t* out_obs) {
    check_idx(env_idx);
    envs_[static_cast<std::size_t>(env_idx)]->save_state(slot, persist_to_disk, out_obs);
}

void Pgm2VecPool::step_batch(
    const uint8_t* actions,
    int repeat_frames,
    uint8_t* out_obs_buf,
    uint8_t* out_vis_buf
) {
    const int n = num_envs();
    run_parallel(n, [&](int i, int tid) {
        auto& env = *envs_[static_cast<std::size_t>(i)];
        auto* rt = runtimes_[static_cast<std::size_t>(tid)].get();
        env.step(
            actions[i],
            repeat_frames,
            out_obs_buf + static_cast<std::size_t>(i) * kObsPacketBytes,
            rt
        );
        if (out_vis_buf) {
            env.render_vision_56x112(out_vis_buf + static_cast<std::size_t>(i) * kVisionRgbBytes);
        }
    });
}

void Pgm2VecPool::step_subset(
    const int* env_indices,
    const uint8_t* actions,
    int count,
    int repeat_frames,
    uint8_t* out_obs_buf,
    uint8_t* out_vis_buf
) {
    for (int k = 0; k < count; ++k) {
        check_idx(env_indices[k]);
    }
    run_parallel(count, [&](int k, int tid) {
        const int idx = env_indices[k];
        auto& env = *envs_[static_cast<std::size_t>(idx)];
        auto* rt = runtimes_[static_cast<std::size_t>(tid)].get();
        env.step(
            actions[k],
            repeat_frames,
            out_obs_buf + static_cast<std::size_t>(k) * kObsPacketBytes,
            rt
        );
        if (out_vis_buf) {
            env.render_vision_56x112(out_vis_buf + static_cast<std::size_t>(k) * kVisionRgbBytes);
        }
    });
}

void Pgm2VecPool::step_one(int env_idx, uint8_t action, int repeat_frames, uint8_t* out_obs) {
    check_idx(env_idx);
    envs_[static_cast<std::size_t>(env_idx)]->step(action, repeat_frames, out_obs, runtimes_[0].get());
}

void Pgm2VecPool::step_raw_one(
    int env_idx, uint8_t bitmask, int repeat_frames, bool cancel_macro, uint8_t* out_obs
) {
    check_idx(env_idx);
    envs_[static_cast<std::size_t>(env_idx)]->step_raw(bitmask, repeat_frames, cancel_macro, out_obs, runtimes_[0].get());
}

void Pgm2VecPool::set_hp_mp_one(int env_idx, int hp, int mp_orbs_plus_1, uint8_t* out_obs) {
    check_idx(env_idx);
    envs_[static_cast<std::size_t>(env_idx)]->set_hp_mp(hp, mp_orbs_plus_1, out_obs);
}

void Pgm2VecPool::render_vision_one(int env_idx, uint8_t* out_rgb_chw) {
    check_idx(env_idx);
    envs_[static_cast<std::size_t>(env_idx)]->render_vision_56x112(out_rgb_chw);
}

void Pgm2VecPool::render_bgra_one(int env_idx, uint8_t* out_bgra) {
    check_idx(env_idx);
    envs_[static_cast<std::size_t>(env_idx)]->render_bgra_448x224(out_bgra);
}

}  // namespace pgm2
