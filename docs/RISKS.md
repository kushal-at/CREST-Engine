# Matrix Engine — Risk Register & Mitigation Plan

| ID | Risk | Severity | Impact | Mitigation |
|---|---|---|---|---|
| R1 | C++/Rust CRT or toolchain mismatch on Windows (`gnu` vs `msvc` Rust target) | High | Linker failures or heap corruption across ABI | Build `matrix_capi` as a `SHARED` DLL with explicit allocator ownership; compile Rust with `x86_64-pc-windows-msvc` matching MSVC C++ build. |
| R2 | Exception or panic unwinding across `extern "C"` boundary | Critical | Undefined behavior / process abort | Enforce `try/catch(...)` in every `matrix_capi` function and `catch_unwind` in every Rust extern callback; cover with automated ABI tests. |
| R3 | Per-entity FFI chatty calls degrading frame time | High | Violates 4.17–16.67 ms budgets | Keep ECS, rendering, physics, and audio inside C++; transfer editor/runtime state in batched POD snapshots or binary buffers. |
| R4 | Fixed-timestep spiral of death under frame spikes | Medium | Unresponsive input / simulation freeze | Clamp accumulated frame delta (`maxFixedStepsPerFrame = 8`, `maxDeltaSeconds = 0.25`) in `Engine`. |
| R5 | Win32 message loop blocking during window resize/drag | Medium | Simulation stalls on Windows | Keep fixed-step clamps active and prepare timer/render separation in Phase 2. |
| R6 | Premature third-party dependency bloat | Medium | Slow CI, broken offline builds | Keep Phase 1 zero-external-dependency (`std` + OS SDK); gate Phase 2+ dependencies (`Vulkan`, `Box2D`, `miniaudio`) cleanly in CMake/Cargo. |
