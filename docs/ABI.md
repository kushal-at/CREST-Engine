# Matrix Engine — C ABI Specification (`matrix_capi`)

## Design Guarantees

1. **ABI Versioning:**
   - Every build embeds `MATRIX_ABI_VERSION_MAJOR`, `MATRIX_ABI_VERSION_MINOR`, `MATRIX_ABI_VERSION_PATCH`.
   - Callers invoke `matrix_abi_version()` and `matrix_abi_is_compatible(expected_major, expected_minor)` before creating handles.
   - Major version changes indicate breaking ABI changes; minor increments are backward-compatible additions.

2. **Panic & Exception Isolation:**
   - **C++ -> C:** Every exported `extern "C"` function wraps its body in `try { ... } catch (const std::exception&) { ... } catch (...) { ... }` and converts failures into `MatrixStatus` + thread-local diagnostic text retrievable via `matrix_last_error_message()`. No C++ exception ever unwinds across the ABI.
   - **Rust -> C:** Any Rust callback passed into C++ (such as the log callback) executes inside `std::panic::catch_unwind(AssertUnwindSafe(...))`. No Rust panic ever unwinds into C++.

3. **Explicit Ownership & Handle Safety:**
   - `MatrixEngineHandle` is an opaque pointer (`typedef struct MatrixEngineOpaque* MatrixEngineHandle;`).
   - Created by `matrix_engine_create(const MatrixEngineConfigC*, MatrixEngineHandle* out_engine)`.
   - Destroyed once by `matrix_engine_destroy(MatrixEngineHandle)`. Passing `NULL` is a safe no-op.
   - No high-frequency per-entity FFI calls exist; telemetry and input snapshots use batched POD structs (`MatrixEngineStatsC`, `MatrixInputSnapshotC`).

4. **Thread Affinity:**
   - **Main-thread affine:** `matrix_engine_create`, `matrix_engine_destroy`, `matrix_engine_step`, `matrix_engine_run`, `matrix_engine_get_stats`, `matrix_engine_get_input_snapshot`.
   - **Thread-safe:** `matrix_abi_version`, `matrix_abi_is_compatible`, `matrix_engine_request_shutdown`, `matrix_engine_ping`, `matrix_last_error_message`, `matrix_set_log_callback`.

5. **Zero-Copy & Minimal Boundary Allocation:**
   - `MatrixStringView` passes `(const char* ptr, size_t len)` without heap copies.
   - Log callbacks borrow message slices valid strictly for the duration of the callback invocation.
