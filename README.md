# CREST Game Engine

**CREST** is a modular, data-oriented 2D/3D game engine and creation suite powered by **Matrix** (Core & 2D/3D Runtime). Built from scratch with **Modern C++20** for the real-time engine runtime and **Rust** for the visual editor, CLI, asset pipeline, and project tooling—bridged through a versioned, panic- and exception-isolated **C ABI** (`matrix_capi`).

![C++20](https://img.shields.io/badge/C%2B%2B-20-blue)
![Rust](https://img.shields.io/badge/Rust-Stable-orange)
![Graphics](https://img.shields.io/badge/Graphics-Direct3D%2012-blueviolet)
![Audio](https://img.shields.io/badge/Audio-WASAPI%20%2B%20Procedural%20SFX-teal)
![Tests](https://img.shields.io/badge/CTest-14%2F14%20Passing-brightgreen)
![License](https://img.shields.io/badge/License-MIT-green)

---

## Architecture Overview

- **CREST** is the top-level Game Engine, Editor, CLI, and distribution ecosystem.
- **Matrix** (`namespace Matrix`, `matrix_*` libraries & Rust crates) is the modular Core, 2D/3D Renderer, Physics, Scene, and Sound runtime inside CREST.

### Highlights

- **Direct3D 12 + Null RHI (`matrix_renderer`, `matrix_renderer2d`, `matrix_renderer3d`):**
  - 2D batched sprite & primitive renderer, 2D dynamic lighting, orthogonal/isometric tilemaps, and particle systems.
  - 3D Forward PBR with `2048×2048` shadow mapping, procedural sky dome, custom HLSL surface/sky shader replacement, `RGBA16F` HDR render targets, OBJ & binary glTF 2.0 (`.glb`) loading.
  - **Skeleton3D & GPU Vertex Skinning:** Full glTF 2.0 `JOINTS_0`, `WEIGHTS_0`, `skins`, `inverseBindMatrices`, and `animations` (`LINEAR` / `STEP` / `CUBICSPLINE`), `Animator3D` blending/crossfading, `128`-bone GPU skinning (`b3` SkinCB in shadow + PBR passes), and `Animator3DComponent`.
- **Procedural Sound Engine (`matrix_sound`, `matrix_audio`):**
  - Zero-dependency procedural SFX creator inspired by `SoLoud::Sfxr`, `LabSound`, `MetaSounds`, `Freeverb`, and physical Foley synthesis.
  - Up to `8` layered tracks per recipe: PolyBLEP oscillators, White/Pink/Brown/Crackle noise, 4-operator FM synthesis, `KarplusStrong` plucked strings, 8-mode `ModalBank` material resonators (`Wood`, `Metal`, `Glass`, `Stone`, `HollowDrum`, `Bell`, `Coin`), `GranularCloud` micro-grain synthesis, and 3-band `FormantVowel` filters (`Growl`, `Ah`, `Ee`, `Oo`, `Robot`).
  - Mastering & FX rack: biquad filter sweeps with LFOs, waveshaping/bitcrushing, phaser, chorus, stereo ping-pong delay, Schroeder-Freeverb stereo reverb, peak normalization, `.crestsfx` recipes, and `.wav` export (PCM16 / IEEE Float32).
  - **31 built-in SFX presets**, seeded variation cue banks (`SoundCueDesc`), spatial 3D `AudioSource3DComponent` ECS integration, and WASAPI real-time mixing.
- **ECS, Scene, Physics & Gameplay (`matrix_ecs`, `matrix_scene`, `matrix_physics2d`, `matrix_physics3d`, `matrix_navigation`, `matrix_scripting`):**
  - Generational `ECS::World`, hierarchical 2D/3D `Scene` with human-readable `.matrixscene` & binary v4 serialization, undo/redo stack, and world partitioning.
  - 2D rigid-body/SAT/raycast physics and 3D SAT/impulse physics + `CharacterController3D` + triggers/overlaps.
  - Sandboxed `ScriptVM`, A* grid navigation, profiling, and plugin system.
- **Rust Tooling & Visual Editor (`matrix_ffi`, `matrix_editor`, `matrix_cli`, `matrix_player`):**
  - Safe Rust FFI (`#![deny(unsafe_op_in_unsafe_fn)]`) over `matrix_capi`.
  - **CREST Editor (`matrix_editor`):** 2D & live D3D12 3D viewport, entity hierarchy & inspector, asset browser, tilemap brush editor, profiler, and **Sound Studio** (preset browser, live playback, waveform preview, seed mutation, WAV export, and entity audio attachment).
  - **CREST CLI (`matrix`):** Project scaffolding, `.matrixpack` asset bundling, headless player, and `matrix sfx` procedural `.wav` generation.

---

## Repository Structure

```text
.
├── CMakeLists.txt           # Top-level CREST C++20 build configuration
├── CMakePresets.json        # MSVC / Ninja / Clang / Sanitizer presets
├── Cargo.toml               # Rust workspace manifest
├── include/matrix/          # Public C++20 & C ABI headers
│   ├── audio/               # Real-time lock-free WASAPI/Null mixer
│   ├── capi/                # Versioned C ABI (matrix_capi.h)
│   ├── core/                # Engine loop, Clock, Logger, Result, AssetVFS
│   ├── ecs/                 # Generational ECS & 2D/3D/Audio/Animator components
│   ├── math/                # 3D vectors, quaternions, matrices, frustum/AABB
│   ├── physics2d/           # 2D physics world & rigid bodies
│   ├── physics3d/           # 3D SAT/impulse physics & CharacterController3D
│   ├── renderer/            # RHI device & Direct3D 12 / Null backends
│   ├── renderer2d/          # 2D batched renderer, camera & lighting
│   ├── renderer3d/          # 3D PBR renderer, MeshBuilder (.glb/.obj), Skeleton3D
│   ├── scene/               # Scene graph, serialization, 3D/audio/animation update
│   └── sound/               # Procedural SoundSynth & SoundEngine runtime
├── engine/                  # C++ subsystem implementations + matrix_player
├── rust/                    # Rust workspace crates
│   ├── matrix_ffi/          # Safe Rust bindings & FFI smoke tests
│   ├── matrix_assets/       # Asset scanning & .matrixpack packer
│   ├── matrix_build/        # Build & player orchestration
│   ├── matrix_project/      # .matrixproject manifest & path validation
│   ├── matrix_serializer/   # Deterministic binary serialization helpers
│   ├── matrix_cli/          # `matrix` developer CLI (incl. `matrix sfx`)
│   └── matrix_editor/       # Visual 2D/3D Editor + Sound Studio
├── examples/                # Sample games & demos (mortal2d, procedural_world, etc.)
├── tests/                   # C++ unit, fuzz, and integration test suites
├── benchmarks/              # ECS & Renderer2D benchmarks
└── scripts/                 # Build & verification scripts
```

---

## Quick Start (Windows x64)

### Prerequisites
- **Visual Studio 2022** (or Build Tools) with C++20 MSVC x64 & Windows SDK (`d3d12`, `dxgi`, `d3dcompiler`)
- **CMake 3.24+** & **Ninja**
- **Rust** (`stable-x86_64-pc-windows-msvc`)

### Build & Run Full Verification Suite

```powershell
# Builds all C++ targets (/W4 /WX), runs all 14 CTest suites, builds Rust workspace & FFI tests
./scripts/build_and_test.ps1 -Preset win-msvc-relwithdebinfo -SkipWindowTest
```

### Generate Procedural Sound Effects from CLI

```powershell
# List all 31 built-in procedural SFX presets
cargo run -p matrix_cli -- sfx list

# Synthesize a seeded explosion with variation, pitch scaling, and reverb to WAV
cargo run -p matrix_cli -- sfx gen Explosion boom.wav --seed 2026 --var 0.12 --pitch 0.9 --reverb 0.35

# Render a multi-layer .crestsfx recipe file to WAV
cargo run -p matrix_cli -- sfx recipe custom.crestsfx out.wav
```

### Launch the CREST Editor or Standalone Player

```powershell
# Run the visual CREST Editor (includes 2D/3D Viewport & Sound Studio)
cargo run -p matrix_editor

# Run standalone CREST Player in headless mode
./build/win-msvc-relwithdebinfo/bin/matrix_player.exe --sample --headless --frames 60
```

---

## License

Licensed under the [MIT License](LICENSE).
