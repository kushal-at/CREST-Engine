# Matrix Engine — Architecture & Phase 0 Specification

## 1. Architecture Overview

Matrix Engine separates **runtime execution** (C++20/23) from **authoring, asset compilation, and editor tooling** (Stable Rust) across a minimal, versioned **C ABI boundary (`matrix_capi`)**.

```text
+-------------------------------------------------------------------+
|                        RUST ECOSYSTEM                             |
|  matrix_editor  |  matrix_cli  |  matrix_build  |  matrix_assets  |
|  matrix_project |  matrix_serializer                              |
+---------------------------------+---------------------------------+
                                  |
                         matrix_ffi (Safe Rust)
                                  |
==================== Versioned C ABI (matrix_capi) ====================
         Opaque Handles | Error Structs | Panic/Exception Fences
                                  |
+-------------------------------------------------------------------+
|                        C++20 ENGINE RUNTIME                       |
|  Engine Loop & Application Lifecycle (engine/core)                |
|  +-----------------------+  +----------------------------------+  |
|  | Input System          |  | Platform Abstraction             |  |
|  | (engine/input)        |  | (engine/platform: Win32/Headless)|  |
|  +-----------+-----------+  +----------------+-----------------+  |
|              |                               |                    |
|              +---------------+---------------+                    |
|                              v                                    |
|                 Core Services (Clock, Logger, Events, Result)     |
+-------------------------------------------------------------------+
```

### Design Principles
- **Data-oriented & cache-friendly**: Value semantics, contiguous storage, zero hidden per-frame heap allocations in the main loop.
- **No monolithic singletons**: `Matrix::Engine` explicitly owns subsystems (`Platform`, `InputSystem`, `EventBus`, `Clock`) with deterministic initialization and reverse-order shutdown.
- **Fixed-timestep simulation + independent render/frame pacing**: Accumulator-based fixed step with spiral-of-death clamping (`maxAccumulatedSeconds`) and hybrid sleep/spin frame limiter.
- **Headless parity**: Every runtime test and dedicated-server workload runs the identical `Engine::step()` loop without a windowing server.

## 2. Module Ownership Breakdown

| Module | Language | Responsibility | Current Phase |
|---|---|---|---|
| `engine/core` | C++20 | `Engine`, `Application`, `Clock`, `FramePacer`, `Logger`, `EventBus`, `Result<T>` | Phase 1 |
| `engine/platform` | C++20 | OS windows, monitors, DPI, OS event pump (`Win32`, `Headless`) | Phase 1 |
| `engine/input` | C++20 | Keyboard/mouse/gamepad state, edge detection, action maps | Phase 1 |
| `engine/capi` | C11 / C++20 | Versioned C ABI shared library (`matrix_capi`) | Phase 1 |
| `engine/ecs` | C++20 | Archetype SoA ECS, queries, parallel scheduler | Phase 3 |
| `engine/renderer` / `renderer2d` | C++20 | RHI (Direct3D 12 + Null; Vulkan planned) + batched 2D renderer | Phase 2 |
| `engine/physics2d` / `audio` | C++20 | 2D rigid-body physics abstraction & lock-free audio | Phase 4 |
| `rust/matrix_ffi` | Rust | Safe RAII wrapper over `matrix_capi` | Phase 1 |
| `rust/matrix_project` | Rust | `.matrixproject` parsing, validation, path safety | Phase 1 |
| `rust/matrix_serializer` | Rust | Versioned deterministic serialization format helpers | Phase 1 |
| `rust/matrix_assets` | Rust | Content-addressed / UUID asset DB & importers | Phase 1 (base), Phase 6 |
| `rust/matrix_build` | Rust | CMake/Cargo orchestration & packaging | Phase 1 (base), Phase 6 |
| `rust/matrix_cli` | Rust | `matrix` CLI for build, smoke test, project creation | Phase 1 |
| `rust/matrix_editor` | Rust | Native editor shell & runtime host | Phase 1 (host), Phase 5 |

## 3. Dependency Graph (Strict Acyclic DAG)

```text
matrix_core   (no internal deps)
   ^
   +--- matrix_input    (depends on: matrix_core)
   ^
   +--- matrix_platform (depends on: matrix_core, matrix_input)
   ^
   +--- matrix_capi     (depends on: matrix_core, matrix_platform, matrix_input)
           ^
           +--- matrix_ffi (Rust)
                   ^
                   +--- matrix_build / matrix_cli / matrix_editor

matrix_serializer (Rust, std only)
   ^
   +--- matrix_project
   +--- matrix_assets
           ^
           +--- matrix_build / matrix_cli / matrix_editor
```

No circular dependencies exist; CMake enforces `PUBLIC`/`PRIVATE` link boundaries.

## 4. Initial Graphics Backend Decision & Phase 2 Implementation

- **Implemented RHI Backends:**
  - **Direct3D 12 (`engine/renderer/rhi_d3d12.cpp`):** Hardware-accelerated Windows x64 backend (`ID3D12Device`, `IDXGISwapChain3`, 16 MiB per-frame upload ring, shader-visible SRV ring for 8 textures/draw, HLSL SM 5.0 + `ShaderCache`, offscreen render targets, `ID3D12QueryHeap` GPU timestamps).
  - **Null Verification RHI (`engine/renderer/rhi_null.cpp`):** Generational handle & batching verification for headless tests/CI.
- **Cross-Platform RHI Plan:** `engine/renderer` defines `IRHIDevice` so **Vulkan 1.3** (Linux/Steam Deck/Windows when Vulkan SDK is installed) and **Metal** (macOS/iOS) plug in without modifying `renderer2d`.

## 5. Engine Initialization & Shutdown Sequence

1. **Pre-init:** Configure `Logger` sinks and log level from `EngineConfig`.
2. **Platform Init:** `Platform::create()` initializes OS state (e.g., DPI awareness on Windows) and enumerates monitors.
3. **Window Init (if `!config.headless`):** `Platform::createWindow(config.window)` creates the native window (`HWND` on Win32) and attaches input event forwarding.
4. **Input Init:** `InputSystem::initialize()` resets state and registers default bindings.
5. **Clock & Pacer Init:** `Clock::reset()` captures monotonic `t0`; `FramePacer` configures target frame time and fixed timestep.
6. **Application Hook:** `app.onInitialize(engine)` runs; failure aborts startup and runs reverse cleanup.
7. **Main Loop (`Engine::run` / `Engine::step`):**
   - Begin frame: `InputSystem::beginFrame()`, `Platform::pollEvents()`.
   - Process queued platform/input events (`app.onEvent`).
   - Fixed update loop: while `accumulator >= fixedDt` (capped by `maxFixedStepsPerFrame`), call `app.onFixedUpdate(fixedDt)`.
   - Variable update & render: `app.onUpdate(dt)`, `app.onRender(alpha)`.
   - Frame pacing: sleep + yield/spin to honor `maxFps` (when enabled and not VSync-blocked).
8. **Shutdown (Reverse Order, Always Executed):**
   - `app.onShutdown(engine)`
   - Destroy `Window`
   - Shutdown `Platform`
   - Flush `Logger`

## 6. Memory Ownership Model

- **C++ Runtime:** Strict RAII (`std::unique_ptr` for polymorphic subsystem ownership, value types for POD configs/snapshots, `std::span` / `std::string_view` for non-owning views). Raw owning pointers are forbidden outside `matrix_capi` opaque handle allocation (`new` paired strictly with `matrix_engine_destroy`).
- **Rust Side:** `matrix_ffi::Engine` owns `NonNull<MatrixEngineOpaque>` and releases it in `Drop`. Borrowed strings returned by C (`MatrixStringView`) are copied into Rust `String` or bounded by `'a` lifetimes tied to immutable borrows.
- **Cross-ABI Ownership Rule:** Memory allocated by C++ is freed only by C++; memory allocated by Rust is freed only by Rust.
