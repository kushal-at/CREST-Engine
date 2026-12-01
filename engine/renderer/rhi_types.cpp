#include "matrix/renderer/rhi_types.hpp"

namespace Matrix::RHI {

const char* backendKindName(BackendKind kind) noexcept {
    switch (kind) {
    case BackendKind::Auto: return "Auto";
    case BackendKind::Direct3D12: return "Direct3D12";
    case BackendKind::Null: return "Null";
    }
    return "Unknown";
}

} // namespace Matrix::RHI
