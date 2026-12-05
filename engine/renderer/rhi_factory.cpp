#include "matrix/renderer/rhi_device.hpp"

namespace Matrix::RHI {

Result<std::unique_ptr<IRHIDevice>> createNullRHIDevice(const DeviceDesc& desc);
#if defined(_WIN32)
Result<std::unique_ptr<IRHIDevice>> createD3D12RHIDevice(const DeviceDesc& desc);
#elif defined(__ANDROID__)
Result<std::unique_ptr<IRHIDevice>> createGLES3RHIDevice(const DeviceDesc& desc);
#endif

Result<std::unique_ptr<IRHIDevice>> createRHIDevice(const DeviceDesc& desc) {
    switch (desc.backend) {
    case BackendKind::Null:
        return createNullRHIDevice(desc);
    case BackendKind::Direct3D12:
#if defined(_WIN32)
        return createD3D12RHIDevice(desc);
#else
        return Result<std::unique_ptr<IRHIDevice>>::err(
            ErrorCode::NotSupported, "Direct3D12 backend is only available on Windows");
#endif
    case BackendKind::OpenGLES3:
#if defined(__ANDROID__)
        return createGLES3RHIDevice(desc);
#else
        return Result<std::unique_ptr<IRHIDevice>>::err(
            ErrorCode::NotSupported, "OpenGL ES 3.0 backend is enabled on Android targets");
#endif
    case BackendKind::Auto:
#if defined(_WIN32)
        if (desc.nativeWindowHandle != nullptr) {
            return createD3D12RHIDevice(desc);
        }
        return createNullRHIDevice(desc);
#elif defined(__ANDROID__)
        return createGLES3RHIDevice(desc);
#else
        return createNullRHIDevice(desc);
#endif
    }
    return Result<std::unique_ptr<IRHIDevice>>::err(ErrorCode::InvalidArgument,
                                                     "Unknown RHI backend kind");
}

} // namespace Matrix::RHI
