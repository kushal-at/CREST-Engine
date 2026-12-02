<div align="center">

# CREST Game Engine

**A zero-dependency, data-oriented 2D/3D game engine, VFX core, and procedural audio workstation — powered by Matrix Core.**

[![Release](https://img.shields.io/github/v/release/kushal-at/Matrix-Engine-Legacy?color=blue&label=Release)](https://github.com/kushal-at/Matrix-Engine-Legacy/releases)
[![C++20](https://img.shields.io/badge/Runtime-C%2B%2B20-00599C?logo=cplusplus&logoColor=white)](CMakeLists.txt)
[![Rust](https://img.shields.io/badge/Tooling-Rust-DEA584?logo=rust&logoColor=white)](Cargo.toml)
[![Direct3D 12](https://img.shields.io/badge/Graphics-Direct3D%2012%20%2F%20Null%20RHI-6B4FBB)](engine/renderer/rhi_d3d12.cpp)
[![FrostCrest VFX](https://img.shields.io/badge/VFX-FrostCrest%20SoA%20Engine-38BDF8)](include/matrix/frostcrest/frost_manager.hpp)
[![Sound Engine](https://img.shields.io/badge/Audio-WASAPI%20%2B%20Procedural%20SFX-008080)](include/matrix/sound/sound_engine.hpp)
[![Tests](https://img.shields.io/badge/CTest-15%2F15%20Passing-2EA44F)](tests/CMakeLists.txt)
[![License: MIT](https://img.shields.io/badge/License-MIT-green.svg)](LICENSE)

[Download Release](https://github.com/kushal-at/Matrix-Engine-Legacy/releases/tag/v0.1.0) •
[Features](#-feature-matrix) •
[FrostCrest VFX](#-frostcrest-effect-engine) •
[UI Framework](#-ui-framework--gpu-sdf-2d) •
[Sound Engine](#-crest-sound-engine) •
[Quick Start](#-quick-start) •
[Architecture](#-architecture--crates)

</div>

---

## Why CREST?

CREST pairs a **strict, zero-external-dependency C++20 runtime (`Matrix`)** with a **safe Rust editor, CLI, and asset pipeline** connected over an exception- and panic-isolated C ABI (`matrix_capi`):

- **Fast, native graphics without third-party SDK bloat** — Custom Direct3D 12 & Null RHI backends, Forward PBR with 2048×2048 shadow maps, procedural sky dome, custom HLSL shader hooks, `RGBA16F` HDR targets, `.glb`/`.obj` mesh loading, and **128-bone GPU vertex skinning**.
- **FrostCrest Effect Engine (`Matrix::FrostCrest`)** — High-throughput 3D VFX system inspired by Effekseer's core node graph: contiguous Structure-of-Arrays (`ParticlePoolSoA`) pooling, `O(1)` ribbon compaction, pre-baked `8×8×8` 3D Curl Noise, `JobSystem` multi-threaded simulation, frustum culling, and batched Alpha/Additive GPU rendering.
- **GPU SDF UI & TrueType Typography (`Matrix::UI`)** — Single-quad SDF rounded/chamfered surfaces, radial rings, hardware scissor clipping, TrueType font atlases (`UIFont` / `UIFontSet` with kerning & tabular numerals), supersampled 9-slice & icon assets (`UIAssetPack`), radial wheels, sculpted ability slots, and borderless game menus.
- **Data-oriented ECS & complete gameplay stack** — Generational `ECS::World`, hierarchical 2D/3D `Scene` with text (`.matrixscene`) & deterministic binary serialization, undo/redo, 2D & 3D SAT/impulse physics + `CharacterController3D`, A* grid navigation, sandboxed `ScriptVM`, networking, and `.matrixpack` VFS.
- **Built-in Procedural Sound Effects Creator (`Matrix::Sound`)** — Synthesize explosions, footsteps, impacts, retro arcade cues, sci-fi lasers, vocal growls, and ambient textures from math & physical modeling with **zero external `.wav` files**, or export to PCM16/F32 `.wav`.
- **Visual Studio & Developer CLI (`matrix_editor` & `matrix`)** — Live 2D & Direct3D 12 3D viewport, entity hierarchy & inspector, tilemap editor, profiler, asset browser, and interactive **Sound Studio** written in Rust (`egui` / `wgpu`).

---

## Code-First or Editor-First

Use **CREST Editor** (`matrix_editor.exe`) visually, or drop directly into C++20 for tight control:

```cpp
#include "matrix/frostcrest/frost_manager.hpp"
#include "matrix/scene/scene.hpp"
#include "matrix/sound/sound_engine.hpp"

void setupHeroAndEffects(Matrix::Scene& scene,
                         Matrix::Sound::SoundEngine& sound,
                         Matrix::FrostCrest::FrostManager& vfx) {
    // 1. Spawn a rigged, GPU-skinned 3D character from binary glTF (.glb)
    const auto hero = scene.createEntity("Hero");
    scene.world().add<Matrix::ECS::Transform3D>(hero, {{0.0f, 0.0f, 0.0f}});

    Matrix::ECS::MeshRenderer3DComponent mesh;
    mesh.primitive = Matrix::ECS::MeshPrimitive3D::SkinnedGlb;
    mesh.meshPath  = "assets/character/hero.glb";
    scene.world().add<Matrix::ECS::MeshRenderer3DComponent>(hero, mesh);
    scene.world().add<Matrix::ECS::Animator3DComponent>(hero, {});

    // 2. Spawn multi-node FrostCrest VFX + spatial procedural audio
    (void)vfx.playPreset(Matrix::FrostCrest::FrostPreset::FrostNova, {0.0f, 0.5f, 0.0f});

    Matrix::ECS::AudioSource3DComponent voice;
    voice.clipUri     = "sfx:Explosion";
    voice.spatial     = true;
    voice.playOnStart = true;
    voice.variation   = 0.12f;
    scene.world().add<Matrix::ECS::AudioSource3DComponent>(hero, voice);

    // 3. Per-frame update
    scene.updateTransforms();
    scene.updateAnimations(1.0f / 60.0f);
    scene.updateAudio(sound, 1.0f / 60.0f);
    vfx.update(1.0f / 60.0f, {0.0f, 1.8f, -6.0f});
}
```

---

## Feature Matrix

| Subsystem | Capabilities | Implementation |
| :--- | :--- | :--- |
| **Core & VFS** | Engine pacing, fixed/variable loop, arena/slab/pool allocators, thread-pool job system, `.matrixpack` VFS, structured logging | [`engine/core`](engine/core), [`engine/memory`](engine/memory), [`engine/jobs`](engine/jobs) |
| **2D & GPU SDF UI** | Batched quads & GPU SDF rounded/chamfered/ring pipeline, scissor clip stack, TrueType `UIFont` + `UIAssetPack`, radial wheels, ability slots, fade-scrim game menus | [`engine/renderer2d`](engine/renderer2d), [`engine/ui`](engine/ui) |
| **3D Renderer & Skinning** | Forward PBR (`Metallic/Roughness/Normal/Emissive`), 2048² shadows, procedural sky dome, custom HLSL shader override, HDR (`RGBA16F`), `.obj` & `.glb` loader, `Skeleton3D`, `Animator3D`, 128-bone GPU vertex skinning (`b3` SkinCB) | [`engine/renderer3d`](engine/renderer3d), [`engine/renderer`](engine/renderer) |
| **FrostCrest VFX** | Contiguous `ParticlePoolSoA`, `O(1)` ribbon/track compaction, `8×8×8` Curl Noise LUT, ForceFields (`Gravity`, `Wind`, `Vortex`, `Turbulence`, `Drag`, `Attractor`), collisions, LOD, `.frostfx` JSON, 8 presets, `JobSystem` parallel updates, Alpha/Additive D3D12 batching | [`engine/frostcrest`](engine/frostcrest), [`include/matrix/frostcrest`](include/matrix/frostcrest) |
| **Physics 2D & 3D** | 2D & 3D SAT/impulse rigid bodies (`Static`, `Dynamic`, `Kinematic`), box/sphere/capsule/convex shapes, raycasts, triggers, overlaps, `CharacterController3D` | [`engine/physics2d`](engine/physics2d), [`engine/physics3d`](engine/physics3d) |
| **ECS & Scene** | Generational entities, parent-child hierarchies, `.matrixscene` text & binary v4 snapshots, undo/redo history, world partition cells | [`engine/ecs`](engine/ecs), [`engine/scene`](engine/scene) |
| **Sound Engine** | WASAPI + lock-free real-time mixer, PolyBLEP, 4-Op FM, Karplus-Strong, 8-mode Modal Resonator Bank, Granular cloud, Formant vocal filter, Schroeder-Freeverb, 31 presets, `.crestsfx` recipes, `.wav` export | [`engine/sound`](engine/sound), [`engine/audio`](engine/audio) |
| **Gameplay & Plugins** | Grid A* pathfinding, orthogonal/isometric tilemaps, sandboxed `ScriptVM`, frame profiler, dynamic plugin manager, optional networking | [`engine/navigation`](engine/navigation), [`engine/tilemap`](engine/tilemap), [`engine/scripting`](engine/scripting), [`engine/plugins`](engine/plugins) |
| **Editor, CLI & Runtime** | Visual 2D/3D Editor + **Sound Studio** (`matrix_editor`), developer CLI (`matrix`), standalone runtime (`matrix_player`) | [`rust/matrix_editor`](rust/matrix_editor), [`rust/matrix_cli`](rust/matrix_cli), [`engine/player`](engine/player) |

---

## FrostCrest Effect Engine

**`Matrix::FrostCrest`** is CREST's stripped, high-throughput 3D visual effects engine designed for real-time combat and HDR bloom pipelines:

- **Zero-Allocation Contiguous SoA Pool:** Stores positions, velocities, lifetimes, colors, scales, rotations, and linked ribbon indices in cache-friendly parallel arrays with `O(1)` swap-remove compaction.
- **Node Types & Simulation:** Supports `Sprite`, `Ribbon`, `Ring`, `Track`, and `Model` nodes; `Point`/`Sphere`/`Circle`/`Line`/`Cone` spawn shapes; `FCurve4` + easing evaluators; pre-baked `8×8×8` `LightCurlNoise3D` turbulence; force fields; ground + external raycast collisions; distance LOD; and death-trigger spawning.
- **Parallel Simulation & 1–2 Draw Call Batching:** Updates via `updateParallel(dt, jobs, camPos)` (`JobSystem::parallelFor`) and renders frustum-culled particles into at most two dynamic VB/IB GPU draw calls (`AlphaBlend` + `Additive` PSOs, compatible with `RGBA16F` HDR targets).
- **8 Built-In Presets + `.frostfx` JSON:** `MuzzleFlash`, `ImpactSparks`, `HeadshotCrit`, `SmokePlume`, `FlashbangNova`, `SonarPulse`, `SwordSlash`, and `FrostNova`.

```powershell
# Run the FrostCrest sequential vs. 4-worker parallel benchmark
.\build\win-msvc-relwithdebinfo\bin\matrix_bench_frostcrest.exe
```

---

## UI Framework & GPU SDF 2D

**`Matrix::UI`** and **`Matrix::Renderer2D`** separate fast batched sprites from modern game UI rendering:

- **GPU SDF Shape Pipeline (`Renderer2D::drawSdfBox` / `drawSdfRing`):** Renders pixel-perfect anti-aliased rounded rects, 45° chamfered corners, vertical gradients, inner borders, skewed bars (`skewX`), soft offset drop shadows, and circular progress/cooldown arcs in a single quad without vertex tessellation bloat.
- **Hardware Scissor Clipping (`pushClipRect` / `popClipRect`):** Enforces clipped scroll views (`beginScrollView`/`endScrollView`) and minimaps cleanly inside `endPass()`.
- **TrueType Typography (`UIFont` / `UIFontSet`) & Asset Pack (`UIAssetPack`):** Rasterizes crisp mixed-case system/custom `.ttf` fonts with kerning and tabular numerals alongside a 96×96 supersampled 20-icon atlas, 9-slice tactical/sculpted frames, 3D beveled keycap skins, and atmospheric backdrop art.
- **Real-Game Controls:** Curated presets (`ObsidianTactical`, `ModernSlate`, `EditorialBrass`, `CleanLight`), animated `menuItem`/`menuCycle` rows, multi-sector `radialWheel`, `abilitySlot` cooldown tiles, `statBar` with delayed damage trail, `tabBar`, `segmentedControl`, `dropdown`, `textInput`, `beginModal`, tooltips, and toasts.

```powershell
# Run the interactive CREST UI Showcase (or --offscreen-test for headless D3D12 verification)
.\build\win-msvc-relwithdebinfo\bin\matrix_sample_ui_showcase.exe
```

---

## CREST Sound Engine

CREST includes **`Matrix::Sound`**, a layered procedural sound-effects creator usable from C++, the visual **Sound Studio** tab in the editor, and the command line:

- **Synthesis Engines:** Anti-aliased PolyBLEP oscillators (`Sine`, `Square`, `Triangle`, `Sawtooth`, `Pulse`), `White`/`Pink`/`Brown`/`Crackle` noise, **4-Operator FM**, **Karplus-Strong** plucked strings, **Modal Resonator Banks** (`Wood`, `Metal`, `Glass`, `Stone`, `HollowDrum`, `Bell`, `Coin`), and **Granular Clouds**.
- **DSP & Mastering:** Biquad filter sweeps + LFO, 3-band **Formant Vocal Filter** (`Growl`, `Ah`, `Ee`, `Oo`, `Robot`), waveshaper / bitcrusher, phaser, chorus, stereo ping-pong delay, **8-Comb + 4-Allpass Schroeder-Freeverb**, and peak normalizer.
- **Cue Randomization & Export:** Multi-variant `SoundCueDesc` banks (preventing repetitive audio), seeded mutation (`mutateRecipe`), `.crestsfx` recipe files, and 16-bit PCM / 32-bit float `.wav` export.

```powershell
# List all 31 built-in procedural SFX presets
matrix.exe sfx list

# Synthesize a seeded explosion with mutation, pitch scaling, and reverb to WAV
matrix.exe sfx gen Explosion boom.wav --seed 2026 --var 0.12 --pitch 0.9 --reverb 0.35

# Render a custom multi-layer .crestsfx recipe file
matrix.exe sfx recipe my_effect.crestsfx out.wav
```

---

## Quick Start

### Option A — Download Prebuilt Windows x64 Binaries

Grab **`CREST-v0.1.0-win64.zip`** from the [Releases page](https://github.com/kushal-at/Matrix-Engine-Legacy/releases/tag/v0.1.0), extract it, and run from `bin/`:

```powershell
# Launch the CREST Visual Editor (2D/3D Viewport + Sound Studio)
.\bin\matrix_editor.exe

# Or run the UI Showcase / Mortal 2D sample / standalone player
.\bin\matrix_sample_ui_showcase.exe
.\bin\mortal2d.exe
.\bin\matrix_player.exe --sample --headless --frames 60
```

### Option B — Build from Source (Windows x64)

**Requirements:** Visual Studio 2022 (MSVC x64 + Windows SDK), CMake 3.24+, Ninja, and Rust (`stable-x86_64-pc-windows-msvc`).

```powershell
# Clone
git clone https://github.com/kushal-at/Matrix-Engine-Legacy.git CREST
cd CREST

# Full C++20 (/W4 /WX) + Direct3D 12 + Rust build + 15/15 CTest + Cargo FFI verification
./scripts/build_and_test.ps1 -Preset win-msvc-relwithdebinfo -SkipWindowTest
```

Running the tools from source:

```powershell
# Launch the Visual Editor
cargo run -p matrix_editor

# Run CLI commands
cargo run -p matrix_cli -- version
cargo run -p matrix_cli -- new my_game "My Game"
```

---

## Architecture & Crates

```text
CREST/
├── include/matrix/          # Public C++20 & C ABI headers (core, ecs, renderer2d/3d, frostcrest, ui, physics2d/3d, sound, capi)
├── engine/                  # Strictly acyclic C++20 subsystem libraries + matrix_player executable
│   ├── core | memory | jobs | input | platform
│   ├── renderer | renderer2d | renderer3d | frostcrest
│   ├── ecs | scene | physics2d | physics3d
│   ├── audio | sound | animation | tilemap | particles | ui
│   ├── navigation | scripting | profiling | plugins | networking
│   └── capi | player
├── rust/                    # Stable Rust workspace crates (unsafe isolated to matrix_ffi)
│   ├── matrix_ffi           # Safe Rust bindings to matrix_capi + FFI smoke tests
│   ├── matrix_assets        # Asset indexing & .matrixpack packer
│   ├── matrix_build         # Build & standalone player runner
│   ├── matrix_project       # .matrixproject manifest & path validation
│   ├── matrix_serializer    # Deterministic binary serialization helpers
│   ├── matrix_cli           # `matrix` CLI (`new`, `pack`, `play`, `smoke`, `sfx`)
│   └── matrix_editor        # CREST Visual Editor (egui/wgpu + Sound Studio)
├── examples/                # Sample applications (basic_window, pong, platformer, physics_sandbox, ui_showcase, procedural_world, mortal2d)
├── tests/                   # 15 CTest suites (unit, FrostCrest VFX, D3D12 offscreen skinning/UI, fuzz parsers, runtime loop)
├── benchmarks/              # ECS, Renderer2D & FrostCrest throughput benchmarks
└── docs/                    # Architecture, C ABI, Build, Benchmarks & Risk documentation
```

---

## Documentation & Verification

- [Architecture Guide](docs/ARCHITECTURE.md) — Strict acyclic subsystem DAG & runtime design
- [Build & Test Guide](docs/BUILD.md) — CMake presets, MSVC/Clang flags, and sanitizer presets
- [C ABI Specification](docs/ABI.md) — Exception-safe boundary & Rust FFI contract (`matrix_capi`)
- [Benchmarks](docs/BENCHMARKS.md) & [Risk Register](docs/RISKS.md)

---

## License

Licensed under the [MIT License](LICENSE).
