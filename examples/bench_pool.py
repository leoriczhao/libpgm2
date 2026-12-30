#!/usr/bin/env python3
"""Minimal throughput benchmark using LibPgm2VecPool."""

from __future__ import annotations

import argparse
import time

from libpgm2 import LibPgm2VecPool


def main() -> int:
    parser = argparse.ArgumentParser(description="Benchmark LibPgm2VecPool throughput.")
    parser.add_argument("--rom-zip", required=True, help="Path to orleg2.zip")
    parser.add_argument("--state-dir", required=True, help="Directory with .sta or .pgm2snap files")
    parser.add_argument("--slot", required=True, help="Savestate slot name (without extension)")
    parser.add_argument("--envs", type=int, default=8, help="Number of parallel environments")
    parser.add_argument("--threads", type=int, default=None, help="Worker thread count (default: envs)")
    parser.add_argument("--steps", type=int, default=500, help="Steps per environment")
    parser.add_argument("--frame-skip", type=int, default=4, help="Emulated frames per step")
    parser.add_argument("--vision", action="store_true", help="Enable 3x56x112 RGB rendering")
    args = parser.parse_args()

    pattern = [4, 4, 9, 9, 0, 10, 24, 0, 0, 0, 17, 0, 27, 0, 3, 9]
    with LibPgm2VecPool(
        args.envs,
        num_threads=args.threads,
        rom_zip=args.rom_zip,
        state_dir=args.state_dir,
        persist_saves=False,
        use_vision=args.vision,
    ) as pool:
        slots = [args.slot] * args.envs
        warmups = [0] * args.envs
        if args.vision:
            pool.load_batch_vis(slots, warmups)
        else:
            pool.load_batch(slots, warmups)

        # Warm up Dynarmic JIT cache
        for s in range(50):
            acts = [pattern[(s + i) % len(pattern)] for i in range(args.envs)]
            if args.vision:
                pool.step_batch_vis(acts, repeat_frames=args.frame_skip)
            else:
                pool.step_batch(acts, repeat_frames=args.frame_skip)

        if args.vision:
            pool.load_batch_vis(slots, warmups)
        else:
            pool.load_batch(slots, warmups)

        t0 = time.perf_counter()
        for s in range(args.steps):
            acts = [pattern[(s + i * 3) % len(pattern)] for i in range(args.envs)]
            if args.vision:
                obs_list, _ = pool.step_batch_vis(acts, repeat_frames=args.frame_skip)
            else:
                obs_list = pool.step_batch(acts, repeat_frames=args.frame_skip)
            for i, obs in enumerate(obs_list):
                if obs.hp <= 0 or obs.state not in (1, 2):
                    pool.load_one(i, args.slot, warmup_frames=0)
        elapsed = time.perf_counter() - t0

        total_steps = args.envs * args.steps
        total_frames = total_steps * args.frame_skip
        print(
            f"envs={args.envs} threads={pool.num_threads} vision={args.vision} "
            f"elapsed={elapsed:.3f}s throughput={total_steps / elapsed:.1f} step/s "
            f"({total_frames / elapsed:.1f} fps)"
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
