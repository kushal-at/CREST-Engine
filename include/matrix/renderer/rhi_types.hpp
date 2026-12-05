#pragma once

#include "matrix/core/result.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace Matrix::RHI {

enum class BackendKind : std::uint8_t {
    Auto = 0,
    Direct3D12 = 1,
    Null = 2,
    OpenGLES3 = 3
};

enum class TextureFormat : std::uint8_t {
    RGBA8Unorm = 0,
    BGRA8Unorm = 1,
    R8Unorm = 2,
    Depth32F = 3,
    RGBA16F = 4
};

enum class FilterMode : std::uint8_t {
    Nearest = 0,
    Linear = 1
};

enum class WrapMode : std::uint8_t {
    ClampToEdge = 0,
    Repeat = 1
};

enum class BufferUsage : std::uint8_t {
    Vertex = 0,
    Index = 1,
    Constant = 2
};

template <typename Tag>
struct ResourceHandle {
    std::uint32_t id = 0;
    std::uint32_t generation = 0;

    [[nodiscard]] bool isValid() const noexcept { return id != 0; }
    [[nodiscard]] bool operator==(const ResourceHandle& other) const noexcept {
        return id == other.id && generation == other.generation;
    }
    [[nodiscard]] bool operator!=(const ResourceHandle& other) const noexcept {
        return !(*this == other);
    }
};

struct BufferTag {};
struct TextureTag {};
struct ShaderTag {};
struct PipelineTag {};

using BufferHandle = ResourceHandle<BufferTag>;
using TextureHandle = ResourceHandle<TextureTag>;
using ShaderHandle = ResourceHandle<ShaderTag>;
using PipelineHandle = ResourceHandle<PipelineTag>;

struct DeviceDesc {
    BackendKind backend = BackendKind::Auto;
    void* nativeWindowHandle = nullptr;
    std::uint32_t width = 1280;
    std::uint32_t height = 720;
    bool vsync = true;
    bool enableValidation = false;
};

struct BufferDesc {
    BufferUsage usage = BufferUsage::Vertex;
    std::size_t sizeBytes = 0;
    bool dynamic = true;
    const void* initialData = nullptr;
};

struct TextureDesc {
    std::uint32_t width = 1;
    std::uint32_t height = 1;
    TextureFormat format = TextureFormat::RGBA8Unorm;
    FilterMode filter = FilterMode::Nearest;
    WrapMode wrap = WrapMode::ClampToEdge;
    bool renderTarget = false;
    const void* initialData = nullptr;
};

struct ShaderDesc {
    std::string vertexSource;
    std::string pixelSource;
    std::string vertexEntry = "VSMain";
    std::string pixelEntry = "PSMain";
    std::string glslVertexSource{};
    std::string glslPixelSource{};
};

enum class VertexAttribFormat : std::uint8_t {
    Float2 = 0,
    Float3 = 1,
    Float4 = 2,
    UByte4Norm = 3,
    UInt1 = 4,
    UShort4 = 5
};

struct VertexAttribute {
    const char* semanticName = "TEXCOORD";
    std::uint32_t semanticIndex = 0;
    VertexAttribFormat format = VertexAttribFormat::Float2;
    std::uint32_t offset = 0;
};

enum class BlendMode : std::uint8_t {
    Opaque = 0,
    AlphaBlend = 1,
    Additive = 2
};

enum class CullMode : std::uint8_t {
    None = 0,
    Back = 1,
    Front = 2
};

enum class DepthCompare : std::uint8_t {
    LessEqual = 0,
    Less = 1,
    Greater = 2,
    Always = 3
};

enum class PrimitiveTopology : std::uint8_t {
    TriangleList = 0,
    LineList = 1
};

struct PipelineDesc {
    ShaderHandle shader;
    const VertexAttribute* attributes = nullptr;
    std::uint32_t attributeCount = 0;
    std::uint32_t vertexStride = 0;
    BlendMode blendMode = BlendMode::AlphaBlend;
    CullMode cullMode = CullMode::None;
    bool depthTest = false;
    bool depthWrite = false;
    DepthCompare depthCompare = DepthCompare::LessEqual;
    bool depthOnly = false;
    PrimitiveTopology topology = PrimitiveTopology::TriangleList;
    TextureFormat colorFormat = TextureFormat::RGBA8Unorm;
};

struct RenderPassDesc {
    TextureHandle renderTarget{}; // Invalid handle = swapchain backbuffer
    TextureHandle depthTarget{};  // Optional Depth32F texture target (e.g. shadow map)
    float clearColor[4] = {0.06f, 0.08f, 0.11f, 1.0f};
    bool clear = true;
    bool enableDepth = false;
    bool clearDepth = true;
    float depthClearValue = 1.0f;
};

struct RHIStats {
    std::uint64_t drawCalls = 0;
    std::uint64_t verticesSubmitted = 0;
    std::uint64_t indicesSubmitted = 0;
    std::uint64_t pipelineBinds = 0;
    std::uint64_t textureBinds = 0;
    std::uint64_t activeBuffers = 0;
    std::uint64_t activeTextures = 0;
    std::uint64_t gpuMemoryBytes = 0;
    double gpuFrameTimeMs = 0.0;
};

[[nodiscard]] const char* backendKindName(BackendKind kind) noexcept;

} // namespace Matrix::RHI
