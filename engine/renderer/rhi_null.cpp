#include "matrix/renderer/rhi_device.hpp"

#include <algorithm>
#include <cstring>
#include <vector>

namespace Matrix::RHI {

namespace {

std::size_t formatBytesPerPixel(TextureFormat fmt) noexcept {
    switch (fmt) {
    case TextureFormat::RGBA8Unorm:
    case TextureFormat::BGRA8Unorm:
    case TextureFormat::Depth32F:
        return 4;
    case TextureFormat::RGBA16F:
        return 8;
    case TextureFormat::R8Unorm:
        return 1;
    }
    return 4;
}

template <typename EntryT>
struct SlotPool {
    std::vector<EntryT> entries;
    std::vector<std::uint32_t> generations;
    std::vector<bool> alive;
    std::uint32_t activeCount = 0;

    std::pair<std::uint32_t, std::uint32_t> allocate(EntryT value) {
        for (std::size_t i = 0; i < alive.size(); ++i) {
            if (!alive[i]) {
                alive[i] = true;
                entries[i] = std::move(value);
                ++activeCount;
                return {static_cast<std::uint32_t>(i + 1), generations[i]};
            }
        }
        entries.push_back(std::move(value));
        generations.push_back(1u);
        alive.push_back(true);
        ++activeCount;
        return {static_cast<std::uint32_t>(entries.size()), 1u};
    }

    EntryT* get(std::uint32_t id, std::uint32_t gen) noexcept {
        if (id == 0 || id > entries.size()) {
            return nullptr;
        }
        const std::size_t idx = static_cast<std::size_t>(id - 1);
        if (!alive[idx] || generations[idx] != gen) {
            return nullptr;
        }
        return &entries[idx];
    }

    bool release(std::uint32_t id, std::uint32_t gen, EntryT* outRemoved = nullptr) noexcept {
        if (id == 0 || id > entries.size()) {
            return false;
        }
        const std::size_t idx = static_cast<std::size_t>(id - 1);
        if (!alive[idx] || generations[idx] != gen) {
            return false;
        }
        if (outRemoved != nullptr) {
            *outRemoved = std::move(entries[idx]);
        }
        entries[idx] = EntryT{};
        alive[idx] = false;
        ++generations[idx];
        --activeCount;
        return true;
    }
};

} // namespace

class NullRHIDevice final : public IRHIDevice {
public:
    explicit NullRHIDevice(const DeviceDesc& desc)
        : width_(desc.width == 0 ? 1280u : desc.width),
          height_(desc.height == 0 ? 720u : desc.height) {}

    BackendKind backendKind() const noexcept override { return BackendKind::Null; }
    const char* adapterName() const noexcept override { return "Matrix Null Verification RHI"; }
    std::uint32_t swapchainWidth() const noexcept override { return width_; }
    std::uint32_t swapchainHeight() const noexcept override { return height_; }

    Result<void> resizeSwapchain(std::uint32_t width, std::uint32_t height) override {
        width_ = std::max(1u, width);
        height_ = std::max(1u, height);
        return Result<void>::ok();
    }

    Result<BufferHandle> createBuffer(const BufferDesc& desc) override {
        if (desc.sizeBytes == 0) {
            return Result<BufferHandle>::err(ErrorCode::InvalidArgument,
                                             "Buffer sizeBytes must be > 0");
        }
        BufferEntry entry;
        entry.sizeBytes = desc.sizeBytes;
        entry.data.resize(desc.sizeBytes);
        if (desc.initialData != nullptr) {
            std::memcpy(entry.data.data(), desc.initialData, desc.sizeBytes);
        }
        gpuMemoryBytes_ += desc.sizeBytes;
        const auto [id, gen] = buffers_.allocate(std::move(entry));
        return Result<BufferHandle>::ok(BufferHandle{id, gen});
    }

    Result<void> updateBuffer(BufferHandle handle,
                              std::size_t offsetBytes,
                              const void* data,
                              std::size_t sizeBytes) override {
        auto* buf = buffers_.get(handle.id, handle.generation);
        if (buf == nullptr) {
            return Result<void>::err(ErrorCode::InvalidArgument, "Invalid BufferHandle");
        }
        if (data == nullptr || offsetBytes > buf->sizeBytes || sizeBytes > buf->sizeBytes - offsetBytes) {
            return Result<void>::err(ErrorCode::InvalidArgument, "Buffer update out of bounds");
        }
        std::memcpy(buf->data.data() + offsetBytes, data, sizeBytes);
        return Result<void>::ok();
    }

    void destroyBuffer(BufferHandle handle) noexcept override {
        BufferEntry removed;
        if (buffers_.release(handle.id, handle.generation, &removed)) {
            gpuMemoryBytes_ -= removed.sizeBytes;
        }
    }

    Result<TextureHandle> createTexture(const TextureDesc& desc) override {
        if (desc.width == 0 || desc.height == 0) {
            return Result<TextureHandle>::err(ErrorCode::InvalidArgument,
                                              "Texture dimensions must be non-zero");
        }
        const std::size_t bpp = formatBytesPerPixel(desc.format);
        constexpr std::size_t kMaxNullTextureBytes = 512ULL * 1024ULL * 1024ULL;
        const std::size_t w = static_cast<std::size_t>(desc.width);
        const std::size_t h = static_cast<std::size_t>(desc.height);
        if (w > (kMaxNullTextureBytes / bpp) / h) {
            return Result<TextureHandle>::err(ErrorCode::InvalidArgument,
                                              "Texture dimensions exceed maximum allocation size");
        }
        const std::size_t bytes = w * h * bpp;
        TextureEntry entry;
        entry.byteSize = bytes;
        entry.pixels.resize(bytes);
        if (desc.initialData != nullptr) {
            std::memcpy(entry.pixels.data(), desc.initialData, bytes);
        }
        gpuMemoryBytes_ += bytes;
        const auto [id, gen] = textures_.allocate(std::move(entry));
        return Result<TextureHandle>::ok(TextureHandle{id, gen});
    }

    Result<void> updateTexture(TextureHandle handle,
                               const void* data,
                               std::size_t sizeBytes) override {
        auto* tex = textures_.get(handle.id, handle.generation);
        if (tex == nullptr) {
            return Result<void>::err(ErrorCode::InvalidArgument, "Invalid TextureHandle");
        }
        if (data == nullptr || sizeBytes > tex->byteSize) {
            return Result<void>::err(ErrorCode::InvalidArgument, "Texture update out of bounds");
        }
        std::memcpy(tex->pixels.data(), data, sizeBytes);
        return Result<void>::ok();
    }

    void destroyTexture(TextureHandle handle) noexcept override {
        TextureEntry removed;
        if (textures_.release(handle.id, handle.generation, &removed)) {
            gpuMemoryBytes_ -= removed.byteSize;
        }
    }

    Result<ShaderHandle> createShader(const ShaderDesc& desc) override {
        if (desc.vertexSource.empty() || desc.pixelSource.empty()) {
            return Result<ShaderHandle>::err(ErrorCode::InvalidArgument,
                                             "Shader source must not be empty");
        }
        const auto [id, gen] = shaders_.allocate(1);
        return Result<ShaderHandle>::ok(ShaderHandle{id, gen});
    }

    void destroyShader(ShaderHandle handle) noexcept override {
        (void)shaders_.release(handle.id, handle.generation);
    }

    Result<PipelineHandle> createPipeline(const PipelineDesc& desc) override {
        if (shaders_.get(desc.shader.id, desc.shader.generation) == nullptr) {
            return Result<PipelineHandle>::err(ErrorCode::InvalidArgument,
                                               "Invalid ShaderHandle in PipelineDesc");
        }
        const auto [id, gen] = pipelines_.allocate(1);
        return Result<PipelineHandle>::ok(PipelineHandle{id, gen});
    }

    void destroyPipeline(PipelineHandle handle) noexcept override {
        (void)pipelines_.release(handle.id, handle.generation);
    }

    Result<void> beginFrame() override {
        frameStats_ = RHIStats{};
        frameStats_.activeBuffers = buffers_.activeCount;
        frameStats_.activeTextures = textures_.activeCount;
        frameStats_.gpuMemoryBytes = gpuMemoryBytes_;
        return Result<void>::ok();
    }

    Result<void> beginRenderPass(const RenderPassDesc& /*desc*/) override {
        return Result<void>::ok();
    }

    void setViewport(float /*x*/, float /*y*/, float /*width*/, float /*height*/) override {}
    void setScissor(std::int32_t /*x*/, std::int32_t /*y*/,
                    std::uint32_t /*width*/, std::uint32_t /*height*/) override {}

    void setPipeline(PipelineHandle /*pipeline*/) override { ++frameStats_.pipelineBinds; }
    void setVertexBuffer(BufferHandle /*buffer*/, std::uint32_t /*strideBytes*/) override {}
    void setIndexBuffer(BufferHandle /*buffer*/) override {}
    void setConstantBuffer(std::uint32_t /*slot*/, BufferHandle /*buffer*/) override {}
    void bindTexture(std::uint32_t /*slot*/, TextureHandle /*texture*/) override {
        ++frameStats_.textureBinds;
    }

    void drawIndexed(std::uint32_t indexCount,
                     std::uint32_t /*startIndex*/,
                     std::int32_t /*baseVertex*/) override {
        ++frameStats_.drawCalls;
        frameStats_.indicesSubmitted += indexCount;
        frameStats_.verticesSubmitted += (indexCount / 6u) * 4u;
    }

    void drawIndexedInstanced(std::uint32_t indexCount,
                              std::uint32_t instanceCount,
                              std::uint32_t /*startIndex*/,
                              std::int32_t /*baseVertex*/,
                              std::uint32_t /*startInstance*/) override {
        ++frameStats_.drawCalls;
        frameStats_.indicesSubmitted += static_cast<std::uint64_t>(indexCount) * instanceCount;
    }

    void draw(std::uint32_t vertexCount, std::uint32_t /*startVertex*/) override {
        ++frameStats_.drawCalls;
        frameStats_.verticesSubmitted += vertexCount;
    }

    void endRenderPass() override {}

    Result<void> endFrame() override {
        lastStats_ = frameStats_;
        lastStats_.activeBuffers = buffers_.activeCount;
        lastStats_.activeTextures = textures_.activeCount;
        lastStats_.gpuMemoryBytes = gpuMemoryBytes_;
        return Result<void>::ok();
    }

    void pushDebugMarker(std::string_view /*name*/) noexcept override {}
    void popDebugMarker() noexcept override {}
    void waitIdle() noexcept override {}

    Result<void> readbackBackbuffer(std::vector<std::uint8_t>& outRgba,
                                      std::uint32_t& outWidth,
                                      std::uint32_t& outHeight) override {
        outWidth = width_;
        outHeight = height_;
        outRgba.assign(static_cast<std::size_t>(width_) * height_ * 4u, 20u);
        return Result<void>::ok();
    }

    RHIStats stats() const noexcept override { return lastStats_; }

private:
    struct BufferEntry {
        std::size_t sizeBytes = 0;
        std::vector<std::uint8_t> data;
    };
    struct TextureEntry {
        std::size_t byteSize = 0;
        std::vector<std::uint8_t> pixels;
    };

    std::uint32_t width_ = 1280;
    std::uint32_t height_ = 720;
    SlotPool<BufferEntry> buffers_;
    SlotPool<TextureEntry> textures_;
    SlotPool<int> shaders_;
    SlotPool<int> pipelines_;
    std::uint64_t gpuMemoryBytes_ = 0;
    RHIStats frameStats_{};
    RHIStats lastStats_{};
};

Result<std::unique_ptr<IRHIDevice>> createNullRHIDevice(const DeviceDesc& desc) {
    return Result<std::unique_ptr<IRHIDevice>>::ok(std::make_unique<NullRHIDevice>(desc));
}

} // namespace Matrix::RHI
