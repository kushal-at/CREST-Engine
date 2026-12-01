# Matrix Engine — Initial Benchmark Methodology

## Engineering Targets (Non-Guarantees)
- 60 FPS budget: `16.67 ms`
- 120 FPS budget: `8.33 ms`
- 144 FPS budget: `6.94 ms`
- 240 FPS budget: `4.17 ms`

## Measurement Rules
1. Always benchmark **Release** or **RelWithDebInfo** builds (`-O2` / `/O2`), never Debug builds.
2. Record hardware specs (CPU model, core count, RAM, GPU, OS build, compiler version, build preset) alongside every result.
3. Report **P50**, **P95**, **P99**, **mean**, and **max (worst-frame)** frame times in milliseconds across at least 1,000 warmed-up frames (excluding startup frames).
4. Never fabricate or extrapolate unmeasured numbers; only record numbers produced by benchmark binaries run in the target environment.

## Phase 1 Baseline Scope
Phase 1 establishes:
- Headless loop overhead benchmark (`Clock` + `InputSystem::beginFrame()` + `EventBus` dispatch + `FramePacer` bookkeeping with pacing disabled).
- Cross-ABI call overhead baseline (`matrix_engine_ping` and `matrix_engine_step` latency from Rust `matrix_ffi`).

## Phase 2 Measured Baselines (`Renderer2D`)

**Environment:**
- OS: Windows x64
- Compiler / Preset: MSVC `19.44.35230.0`, CMake preset `win-msvc-relwithdebinfo`
- GPU: NVIDIA GeForce RTX 3050 6GB Laptop GPU (`Direct3D 12`, offscreen 1920x1080, VSync off)
- Binary: `matrix_bench_renderer2d.exe --frames 100` (warmup=20; 100k measured 30 frames)

| Workload | Backend | Sprites | Draw Calls | Mean (ms) | P50 (ms) | P95 (ms) | P99 (ms) | Max (ms) | GPU Last (ms) | Throughput |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `1k_animated_sprites_null` | Null Verification RHI | 1,000 | 1 | 0.047 | 0.043 | 0.053 | 0.123 | 0.232 | 0.000 | 21.32M/s |
| `10k_animated_sprites_null` | Null Verification RHI | 10,000 | 1 | 0.497 | 0.489 | 0.546 | 0.664 | 0.847 | 0.000 | 20.11M/s |
| `100k_simple_sprites_null` | Null Verification RHI | 100,000 | 7 | 5.041 | 5.053 | 5.360 | 5.449 | 5.481 | 0.000 | 19.84M/s |
| `1k_animated_sprites_d3d12` | Direct3D 12 (RTX 3050) | 1,000 | 1 | 0.094 | 0.072 | 0.175 | 0.556 | 0.684 | 0.013 | 10.65M/s |
| `10k_animated_sprites_d3d12` | Direct3D 12 (RTX 3050) | 10,000 | 1 | 0.555 | 0.527 | 0.706 | 0.833 | 0.849 | 0.085 | 18.02M/s |
| `100k_simple_sprites_d3d12` | Direct3D 12 (RTX 3050) | 100,000 | 7 | 5.170 | 5.130 | 5.530 | 5.532 | 5.547 | 0.816 | 19.34M/s |

## Phase 3 Measured Baselines (`ECS` Archetype SoA)

**Environment:** Windows x64, MSVC `19.44.35230.0`, `win-msvc-relwithdebinfo`, `JobSystem` (11 workers)
**Binary:** `matrix_bench_ecs.exe`

| Entities | Sequential Create (ms) | `spawnBatch()` (ms) | `each()` 1-Thread (ms) | `parallelEach()` 11 Workers (ms) |
|---:|---:|---:|---:|---:|
| 10,000 | 1.459 | 0.284 | 0.006 | 0.065 |
| 100,000 | 17.563 | 8.842 | 0.070 | 0.141 |
| 1,000,000 | 1088.513 | 921.721 | 1.959 | 1.262 |
