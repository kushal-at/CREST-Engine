#pragma once

#include "matrix/core/result.hpp"
#include "matrix/renderer/rhi_types.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

namespace Matrix::RHI {

/// Rendering Hardware Interface abstracting GPU device, swapchain, and command recording.
class IRHIDevice {
public:
    virtual ~IRHIDevice() = default;

    [[nodiscard]] virtual BackendKind backendKind() const noexcept = 0;
    [[nodiscard]] virtual const char* adapterName() const noexcept = 0;
    [[nodiscard]] virtual std::uint32_t swapchainWidth() const noexcept = 0;
    [[nodiscard]] virtual std::uint32_t swapchainHeight() const noexcept = 0;

    virtual Result<void> resizeSwapchain(std::uint32_t width, std::uint32_t height) = 0;
    virtual Result<void> rebindNativeWindow(void* nativeWindowHandle,
                                            std::uint32_t width,
                                            std::uint32_t height) {
        (void)nativeWindowHandle;
        return resizeSwapchain(width, height);
    }
    virtual void releaseNativeSurface() noexcept {}

    [[nodiscard]] virtual Result<BufferHandle> createBuffer(const BufferDesc& desc) = 0;
    virtual Result<void> updateBuffer(BufferHandle handle,
                                      std::size_t offsetBytes,
                                      const void* data,
                                      std::size_t sizeBytes) = 0;
    virtual void destroyBuffer(BufferHandle handle) noexcept = 0;

    [[nodiscard]] virtual Result<TextureHandle> createTexture(const TextureDesc& desc) = 0;
    virtual Result<void> updateTexture(TextureHandle handle,
                                       const void* data,
                                       std::size_t sizeBytes) = 0;
    virtual void destroyTexture(TextureHandle handle) noexcept = 0;

    [[nodiscard]] virtual Result<ShaderHandle> createShader(const ShaderDesc& desc) = 0;
    virtual void destroyShader(ShaderHandle handle) noexcept = 0;

    [[nodiscard]] virtual Result<PipelineHandle> createPipeline(const PipelineDesc& desc) = 0;
    virtual void destroyPipeline(PipelineHandle handle) noexcept = 0;

    virtual Result<void> beginFrame() = 0;
    virtual Result<void> beginRenderPass(const RenderPassDesc& desc) = 0;
    virtual void setViewport(float x, float y, float width, float height) = 0;
    virtual void setScissor(std::int32_t x, std::int32_t y, std::uint32_t width, std::uint32_t height) = 0;
    virtual void setPipeline(PipelineHandle pipeline) = 0;
    virtual void setVertexBuffer(BufferHandle buffer, std::uint32_t strideBytes) = 0;
    virtual void setIndexBuffer(BufferHandle buffer) = 0;
    virtual void setConstantBuffer(std::uint32_t slot, BufferHandle buffer) = 0;
    virtual void bindTexture(std::uint32_t slot, TextureHandle texture) = 0;
    virtual void drawIndexed(std::uint32_t indexCount,
                             std::uint32_t startIndex = 0,
                             std::int32_t baseVertex = 0) = 0;
    virtual void drawIndexedInstanced(std::uint32_t indexCount,
                                      std::uint32_t instanceCount,
                                      std::uint32_t startIndex = 0,
                                      std::int32_t baseVertex = 0,
                                      std::uint32_t startInstance = 0) {
        for (std::uint32_t i = 0; i < instanceCount; ++i) {
            (void)startInstance;
            drawIndexed(indexCount, startIndex, baseVertex);
        }
    }
    virtual void draw(std::uint32_t vertexCount, std::uint32_t startVertex = 0) {
        (void)vertexCount;
        (void)startVertex;
    }
    virtual void endRenderPass() = 0;
    virtual Result<void> endFrame() = 0;

    virtual void pushDebugMarker(std::string_view name) noexcept = 0;
    virtual void popDebugMarker() noexcept = 0;
    virtual void waitIdle() noexcept = 0;

    virtual Result<void> readbackBackbuffer(std::vector<std::uint8_t>& outRgba,
                                            std::uint32_t& outWidth,
                                            std::uint32_t& outHeight) = 0;

    [[nodiscard]] virtual RHIStats stats() const noexcept = 0;
};

[[nodiscard]] Result<std::unique_ptr<IRHIDevice>> createRHIDevice(const DeviceDesc& desc);

} // namespace Matrix::RHI
