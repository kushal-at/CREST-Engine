#if defined(_WIN32)

#include "matrix/core/logger.hpp"
#include "matrix/renderer/rhi_device.hpp"
#include "matrix/renderer/shader_cache.hpp"

#include <windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace Matrix::RHI {

using Microsoft::WRL::ComPtr;

namespace {

constexpr std::uint32_t kFramesInFlight = 3;
constexpr std::uint32_t kMaxTextures = 1024;
constexpr std::uint32_t kMaxOffscreenRtvs = 64;
constexpr std::uint32_t kMaxOffscreenDsvs = 64;
constexpr std::uint32_t kTextureSlotsPerDraw = 8;
constexpr std::uint32_t kSrvRingPerFrame = 32768; // 4096 draw calls * 8 SRVs per frame
constexpr std::size_t kUploadRingBytesPerFrame = 16u * 1024u * 1024u; // 16 MiB per frame

DXGI_FORMAT toDxgiFormat(TextureFormat fmt) noexcept {
    switch (fmt) {
    case TextureFormat::RGBA8Unorm: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case TextureFormat::BGRA8Unorm: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case TextureFormat::R8Unorm: return DXGI_FORMAT_R8_UNORM;
    case TextureFormat::Depth32F: return DXGI_FORMAT_R32_TYPELESS;
    case TextureFormat::RGBA16F: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    }
    return DXGI_FORMAT_R8G8B8A8_UNORM;
}

D3D12_COMPARISON_FUNC toD3DCompare(DepthCompare cmp) noexcept {
    switch (cmp) {
    case DepthCompare::LessEqual: return D3D12_COMPARISON_FUNC_LESS_EQUAL;
    case DepthCompare::Less: return D3D12_COMPARISON_FUNC_LESS;
    case DepthCompare::Greater: return D3D12_COMPARISON_FUNC_GREATER;
    case DepthCompare::Always: return D3D12_COMPARISON_FUNC_ALWAYS;
    }
    return D3D12_COMPARISON_FUNC_LESS_EQUAL;
}

std::size_t bytesPerPixel(TextureFormat fmt) noexcept {
    if (fmt == TextureFormat::RGBA16F) return 8u;
    return (fmt == TextureFormat::R8Unorm) ? 1u : 4u;
}

DXGI_FORMAT toDxgiVertexFormat(VertexAttribFormat fmt) noexcept {
    switch (fmt) {
    case VertexAttribFormat::Float2: return DXGI_FORMAT_R32G32_FLOAT;
    case VertexAttribFormat::Float3: return DXGI_FORMAT_R32G32B32_FLOAT;
    case VertexAttribFormat::Float4: return DXGI_FORMAT_R32G32B32A32_FLOAT;
    case VertexAttribFormat::UByte4Norm: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case VertexAttribFormat::UInt1: return DXGI_FORMAT_R32_UINT;
    case VertexAttribFormat::UShort4: return DXGI_FORMAT_R16G16B16A16_UINT;
    }
    return DXGI_FORMAT_R32G32_FLOAT;
}

std::size_t alignUp(std::size_t val, std::size_t align) noexcept {
    return (val + align - 1u) & ~(align - 1u);
}

std::string wideToUtf8(const wchar_t* wide) {
    if (wide == nullptr || *wide == L'\0') {
        return {};
    }
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) {
        return {};
    }
    std::string out(static_cast<std::size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, out.data(), needed, nullptr, nullptr);
    return out;
}

template <typename T>
struct HandlePool {
    std::vector<T> items;
    std::vector<std::uint32_t> generations;
    std::vector<bool> alive;
    std::uint32_t activeCount = 0;

    std::pair<std::uint32_t, std::uint32_t> insert(T item) {
        for (std::size_t i = 0; i < alive.size(); ++i) {
            if (!alive[i]) {
                alive[i] = true;
                items[i] = std::move(item);
                ++activeCount;
                return {static_cast<std::uint32_t>(i + 1), generations[i]};
            }
        }
        items.push_back(std::move(item));
        generations.push_back(1u);
        alive.push_back(true);
        ++activeCount;
        return {static_cast<std::uint32_t>(items.size()), 1u};
    }

    T* get(std::uint32_t id, std::uint32_t gen) noexcept {
        if (id == 0 || id > items.size()) {
            return nullptr;
        }
        const std::size_t idx = static_cast<std::size_t>(id - 1);
        if (!alive[idx] || generations[idx] != gen) {
            return nullptr;
        }
        return &items[idx];
    }

    bool remove(std::uint32_t id, std::uint32_t gen, T* outRemoved = nullptr) noexcept {
        if (id == 0 || id > items.size()) {
            return false;
        }
        const std::size_t idx = static_cast<std::size_t>(id - 1);
        if (!alive[idx] || generations[idx] != gen) {
            return false;
        }
        if (outRemoved != nullptr) {
            *outRemoved = std::move(items[idx]);
        }
        items[idx] = T{};
        alive[idx] = false;
        ++generations[idx];
        --activeCount;
        return true;
    }
};

} // namespace

class D3D12RHIDevice final : public IRHIDevice {
public:
    ~D3D12RHIDevice() override {
        waitIdle();
        if (fenceEvent_ != nullptr) {
            CloseHandle(fenceEvent_);
            fenceEvent_ = nullptr;
        }
    }

    Result<void> initialize(const DeviceDesc& desc);

    BackendKind backendKind() const noexcept override { return BackendKind::Direct3D12; }
    const char* adapterName() const noexcept override { return adapterName_.c_str(); }
    std::uint32_t swapchainWidth() const noexcept override { return width_; }
    std::uint32_t swapchainHeight() const noexcept override { return height_; }

    Result<void> resizeSwapchain(std::uint32_t width, std::uint32_t height) override;

    Result<BufferHandle> createBuffer(const BufferDesc& desc) override;
    Result<void> updateBuffer(BufferHandle handle,
                              std::size_t offsetBytes,
                              const void* data,
                              std::size_t sizeBytes) override;
    void destroyBuffer(BufferHandle handle) noexcept override;

    Result<TextureHandle> createTexture(const TextureDesc& desc) override;
    Result<void> updateTexture(TextureHandle handle,
                               const void* data,
                               std::size_t sizeBytes) override;
    void destroyTexture(TextureHandle handle) noexcept override;

    Result<ShaderHandle> createShader(const ShaderDesc& desc) override;
    void destroyShader(ShaderHandle handle) noexcept override;

    Result<PipelineHandle> createPipeline(const PipelineDesc& desc) override;
    void destroyPipeline(PipelineHandle handle) noexcept override;

    Result<void> beginFrame() override;
    Result<void> beginRenderPass(const RenderPassDesc& desc) override;
    void setViewport(float x, float y, float width, float height) override;
    void setScissor(std::int32_t x, std::int32_t y,
                    std::uint32_t width, std::uint32_t height) override;
    void setPipeline(PipelineHandle pipeline) override;
    void setVertexBuffer(BufferHandle buffer, std::uint32_t strideBytes) override;
    void setIndexBuffer(BufferHandle buffer) override;
    void setConstantBuffer(std::uint32_t slot, BufferHandle buffer) override;
    void bindTexture(std::uint32_t slot, TextureHandle texture) override;
    void drawIndexed(std::uint32_t indexCount,
                     std::uint32_t startIndex,
                     std::int32_t baseVertex) override;
    void drawIndexedInstanced(std::uint32_t indexCount,
                              std::uint32_t instanceCount,
                              std::uint32_t startIndex,
                              std::int32_t baseVertex,
                              std::uint32_t startInstance) override;
    void draw(std::uint32_t vertexCount, std::uint32_t startVertex) override;
    void endRenderPass() override;
    Result<void> endFrame() override;

    void pushDebugMarker(std::string_view name) noexcept override;
    void popDebugMarker() noexcept override;
    void waitIdle() noexcept override;

    Result<void> readbackBackbuffer(std::vector<std::uint8_t>& outRgba,
                                      std::uint32_t& outWidth,
                                      std::uint32_t& outHeight) override;

    RHIStats stats() const noexcept override { return lastStats_; }

private:
    struct D3DBuffer {
        BufferUsage usage = BufferUsage::Vertex;
        std::size_t sizeBytes = 0;
        bool dynamic = true;
        ComPtr<ID3D12Resource> staticResource;
        D3D12_GPU_VIRTUAL_ADDRESS activeGpuAddress = 0;
        std::uint32_t activeSizeBytes = 0;
    };

    struct D3DTexture {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        TextureFormat format = TextureFormat::RGBA8Unorm;
        bool renderTarget = false;
        bool depthTexture = false;
        std::size_t byteSize = 0;
        ComPtr<ID3D12Resource> resource;
        D3D12_RESOURCE_STATES currentState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        std::uint32_t srvSlot = UINT32_MAX;
        std::uint32_t rtvSlot = UINT32_MAX;
        std::uint32_t dsvSlot = UINT32_MAX;
    };

    struct D3DShader {
        std::vector<std::uint8_t> vsBytecode;
        std::vector<std::uint8_t> psBytecode;
    };

    struct D3DPipeline {
        ComPtr<ID3D12PipelineState> pso;
        D3D12_PRIMITIVE_TOPOLOGY topology = D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    };

    struct PendingUpload {
        ComPtr<ID3D12Resource> dest;
        ComPtr<ID3D12Resource> staging;
        std::uint32_t width = 0;
        std::uint32_t height = 1;
        std::size_t rowPitch = 0;
        std::size_t alignedPitch = 0;
        std::uint32_t subresourceIndex = 0;
        bool isBuffer = true;
        D3D12_RESOURCE_STATES beforeState = D3D12_RESOURCE_STATE_COPY_DEST;
        D3D12_RESOURCE_STATES afterState = D3D12_RESOURCE_STATE_COMMON;
    };

    struct FrameContext {
        ComPtr<ID3D12CommandAllocator> cmdAllocator;
        ComPtr<ID3D12Resource> uploadBuffer;
        std::uint8_t* uploadMapped = nullptr;
        std::size_t uploadOffset = 0;
        std::uint32_t srvRingOffset = 0;
        std::uint64_t fenceValue = 0;
        std::vector<ComPtr<ID3D12Resource>> retiredResources;
        std::vector<ComPtr<ID3D12PipelineState>> retiredPsos;
        std::vector<std::uint32_t> retiredSrvSlots;
        std::vector<std::uint32_t> retiredRtvSlots;
        std::vector<std::uint32_t> retiredDsvSlots;
    };

    Result<void> createRootSignature();
    Result<void> createSwapchainResources(HWND hwnd);
    Result<void> createOffscreenFallbackTarget();
    Result<void> createMainDepthBuffers();
    Result<void> enqueueUpload(ID3D12Resource* dest,
                               const void* srcData,
                               std::uint32_t width,
                               std::uint32_t height,
                               std::size_t rowPitch,
                               bool isBuffer,
                               D3D12_RESOURCE_STATES beforeState,
                               D3D12_RESOURCE_STATES afterState,
                               std::uint32_t subresourceIndex = 0);
    void recordPendingUploads();
    void retireFrameDeletes(FrameContext& fc) noexcept;
    void transitionResource(ID3D12Resource* res,
                            D3D12_RESOURCE_STATES& currentState,
                            D3D12_RESOURCE_STATES targetState);
    void waitForFenceValue(std::uint64_t targetValue) noexcept;
    void flushSrvTableIfNeeded();

    HWND hwnd_ = nullptr;
    std::uint32_t width_ = 1280;
    std::uint32_t height_ = 720;
    bool vsync_ = true;
    std::string adapterName_ = "Direct3D 12";

    ComPtr<IDXGIFactory4> factory_;
    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12CommandQueue> cmdQueue_;
    ComPtr<ID3D12GraphicsCommandList> cmdList_;
    ComPtr<ID3D12RootSignature> rootSignature_;

    ComPtr<IDXGISwapChain3> swapchain_;
    std::array<ComPtr<ID3D12Resource>, kFramesInFlight> backbuffers_;
    std::array<ComPtr<ID3D12Resource>, kFramesInFlight> offscreenBackbuffers_;
    std::array<ComPtr<ID3D12Resource>, kFramesInFlight> mainDepthBuffers_;
    std::array<D3D12_RESOURCE_STATES, kFramesInFlight> offscreenStates_{
        D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COMMON};
    std::uint32_t lastPresentedFrameIndex_ = 0;

    ComPtr<ID3D12Resource> fallbackWhiteTex_;
    ComPtr<ID3D12Resource> readbackStaging_;
    std::size_t readbackStagingBytes_ = 0;
    ComPtr<ID3D12CommandAllocator> readbackCmdAllocator_;
    std::uint64_t lastReadbackFence_ = 0;

    ComPtr<ID3D12DescriptorHeap> rtvHeap_;
    std::uint32_t rtvDescSize_ = 0;
    ComPtr<ID3D12DescriptorHeap> dsvHeap_;
    std::uint32_t dsvDescSize_ = 0;
    ComPtr<ID3D12DescriptorHeap> srvCpuHeap_;
    ComPtr<ID3D12DescriptorHeap> srvGpuHeap_;
    std::uint32_t srvDescSize_ = 0;

    std::vector<bool> srvSlotUsed_;
    std::vector<bool> rtvSlotUsed_;
    std::vector<bool> dsvSlotUsed_;

    std::array<FrameContext, kFramesInFlight> frames_;
    std::uint32_t frameIndex_ = 0;
    ComPtr<ID3D12Fence> fence_;
    std::uint64_t nextFenceValue_ = 1;
    HANDLE fenceEvent_ = nullptr;

    // GPU timestamp profiling
    ComPtr<ID3D12QueryHeap> timestampHeap_;
    ComPtr<ID3D12Resource> timestampReadback_;
    std::uint64_t gpuTimestampFreq_ = 0;

    std::vector<PendingUpload> pendingUploads_;

    ShaderCache shaderCache_;
    HandlePool<D3DBuffer> buffers_;
    HandlePool<D3DTexture> textures_;
    HandlePool<D3DShader> shaders_;
    HandlePool<D3DPipeline> pipelines_;
    std::uint64_t gpuMemoryBytes_ = 0;

    // Current render pass state
    bool inFrame_ = false;
    bool inRenderPass_ = false;
    TextureHandle activeRenderTarget_{};
    TextureHandle activeDepthTarget_{};
    std::array<D3D12_RESOURCE_STATES, kFramesInFlight> swapchainStates_{
        D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_PRESENT};
    std::array<TextureHandle, kTextureSlotsPerDraw> boundTextures_{};
    bool srvTableDirty_ = true;
    bool srvRingWarned_ = false;

    RHIStats frameStats_{};
    RHIStats lastStats_{};
};

Result<void> D3D12RHIDevice::initialize(const DeviceDesc& desc) {
    hwnd_ = static_cast<HWND>(desc.nativeWindowHandle);
    width_ = std::max(1u, desc.width);
    height_ = std::max(1u, desc.height);
    vsync_ = desc.vsync;

    UINT dxgiFlags = 0;
#if !defined(NDEBUG)
    if (desc.enableValidation) {
        ComPtr<ID3D12Debug> debugCtrl;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debugCtrl)))) {
            debugCtrl->EnableDebugLayer();
            dxgiFlags |= DXGI_CREATE_FACTORY_DEBUG;
        }
    }
#endif

    if (FAILED(CreateDXGIFactory2(dxgiFlags, IID_PPV_ARGS(&factory_)))) {
        return Result<void>::err(ErrorCode::PlatformFailure, "CreateDXGIFactory2 failed");
    }

    ComPtr<IDXGIAdapter1> chosenAdapter;
    ComPtr<IDXGIFactory6> factory6;
    if (SUCCEEDED(factory_.As(&factory6))) {
        for (UINT idx = 0;
             factory6->EnumAdapterByGpuPreference(idx, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                  IID_PPV_ARGS(&chosenAdapter)) != DXGI_ERROR_NOT_FOUND;
             ++idx) {
            DXGI_ADAPTER_DESC1 ad{};
            chosenAdapter->GetDesc1(&ad);
            if ((ad.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0) {
                chosenAdapter.Reset();
                continue;
            }
            if (SUCCEEDED(D3D12CreateDevice(chosenAdapter.Get(), D3D_FEATURE_LEVEL_11_0,
                                            IID_PPV_ARGS(&device_)))) {
                adapterName_ = wideToUtf8(ad.Description);
                break;
            }
            chosenAdapter.Reset();
        }
    }

    if (!device_) {
        // Fallback to WARP software adapter if no hardware D3D12 adapter succeeded.
        ComPtr<IDXGIAdapter> warpAdapter;
        if (FAILED(factory_->EnumWarpAdapter(IID_PPV_ARGS(&warpAdapter))) ||
            FAILED(D3D12CreateDevice(warpAdapter.Get(), D3D_FEATURE_LEVEL_11_0,
                                     IID_PPV_ARGS(&device_)))) {
            return Result<void>::err(ErrorCode::PlatformFailure,
                                     "Failed to create Direct3D 12 device");
        }
        adapterName_ = "Microsoft Basic Render Driver (WARP)";
    }

    D3D12_COMMAND_QUEUE_DESC qDesc{};
    qDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    if (FAILED(device_->CreateCommandQueue(&qDesc, IID_PPV_ARGS(&cmdQueue_)))) {
        return Result<void>::err(ErrorCode::PlatformFailure, "CreateCommandQueue failed");
    }
    (void)cmdQueue_->GetTimestampFrequency(&gpuTimestampFreq_);

    if (FAILED(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)))) {
        return Result<void>::err(ErrorCode::PlatformFailure, "CreateFence failed");
    }
    fenceEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (fenceEvent_ == nullptr) {
        return Result<void>::err(ErrorCode::PlatformFailure, "CreateEventW failed");
    }

    // Descriptor heaps
    D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{};
    rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvDesc.NumDescriptors = kFramesInFlight + kMaxOffscreenRtvs;
    if (FAILED(device_->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&rtvHeap_)))) {
        return Result<void>::err(ErrorCode::PlatformFailure, "CreateDescriptorHeap(RTV) failed");
    }
    rtvDescSize_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    rtvSlotUsed_.assign(kMaxOffscreenRtvs, false);

    D3D12_DESCRIPTOR_HEAP_DESC dsvDesc{};
    dsvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    dsvDesc.NumDescriptors = kFramesInFlight + kMaxOffscreenDsvs;
    if (FAILED(device_->CreateDescriptorHeap(&dsvDesc, IID_PPV_ARGS(&dsvHeap_)))) {
        return Result<void>::err(ErrorCode::PlatformFailure, "CreateDescriptorHeap(DSV) failed");
    }
    dsvDescSize_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
    dsvSlotUsed_.assign(kMaxOffscreenDsvs, false);

    D3D12_DESCRIPTOR_HEAP_DESC srvCpuDesc{};
    srvCpuDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvCpuDesc.NumDescriptors = kMaxTextures;
    srvCpuDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    if (FAILED(device_->CreateDescriptorHeap(&srvCpuDesc, IID_PPV_ARGS(&srvCpuHeap_)))) {
        return Result<void>::err(ErrorCode::PlatformFailure, "CreateDescriptorHeap(CPU SRV) failed");
    }
    srvDescSize_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    srvSlotUsed_.assign(kMaxTextures, false);

    D3D12_DESCRIPTOR_HEAP_DESC srvGpuDesc{};
    srvGpuDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvGpuDesc.NumDescriptors = kFramesInFlight * kSrvRingPerFrame;
    srvGpuDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(device_->CreateDescriptorHeap(&srvGpuDesc, IID_PPV_ARGS(&srvGpuHeap_)))) {
        return Result<void>::err(ErrorCode::PlatformFailure, "CreateDescriptorHeap(GPU SRV) failed");
    }

    // Frame contexts & upload rings
    for (std::uint32_t i = 0; i < kFramesInFlight; ++i) {
        auto& fc = frames_[i];
        if (FAILED(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                   IID_PPV_ARGS(&fc.cmdAllocator)))) {
            return Result<void>::err(ErrorCode::PlatformFailure, "CreateCommandAllocator failed");
        }

        D3D12_HEAP_PROPERTIES heapProps{};
        heapProps.Type = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC bufDesc{};
        bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        bufDesc.Width = kUploadRingBytesPerFrame;
        bufDesc.Height = 1;
        bufDesc.DepthOrArraySize = 1;
        bufDesc.MipLevels = 1;
        bufDesc.SampleDesc.Count = 1;
        bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        if (FAILED(device_->CreateCommittedResource(
                &heapProps, D3D12_HEAP_FLAG_NONE, &bufDesc,
                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&fc.uploadBuffer)))) {
            return Result<void>::err(ErrorCode::PlatformFailure, "CreateCommittedResource(upload) failed");
        }
        D3D12_RANGE readRange{0, 0};
        if (FAILED(fc.uploadBuffer->Map(0, &readRange, reinterpret_cast<void**>(&fc.uploadMapped)))) {
            return Result<void>::err(ErrorCode::PlatformFailure, "Map(upload ring) failed");
        }
    }

    if (FAILED(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                          frames_[0].cmdAllocator.Get(), nullptr,
                                          IID_PPV_ARGS(&cmdList_)))) {
        return Result<void>::err(ErrorCode::PlatformFailure, "CreateCommandList failed");
    }
    cmdList_->Close();

    if (FAILED(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                               IID_PPV_ARGS(&readbackCmdAllocator_)))) {
        return Result<void>::err(ErrorCode::PlatformFailure, "CreateCommandAllocator(readback) failed");
    }

    // Timestamp query heap (2 timestamps per frame)
    D3D12_QUERY_HEAP_DESC qhDesc{};
    qhDesc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
    qhDesc.Count = kFramesInFlight * 2;
    if (SUCCEEDED(device_->CreateQueryHeap(&qhDesc, IID_PPV_ARGS(&timestampHeap_)))) {
        D3D12_HEAP_PROPERTIES rbHeap{};
        rbHeap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC rbDesc{};
        rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rbDesc.Width = kFramesInFlight * 2 * sizeof(std::uint64_t);
        rbDesc.Height = 1;
        rbDesc.DepthOrArraySize = 1;
        rbDesc.MipLevels = 1;
        rbDesc.SampleDesc.Count = 1;
        rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        (void)device_->CreateCommittedResource(
            &rbHeap, D3D12_HEAP_FLAG_NONE, &rbDesc, D3D12_RESOURCE_STATE_COPY_DEST,
            nullptr, IID_PPV_ARGS(&timestampReadback_));
    }

    auto rsRes = createRootSignature();
    if (!rsRes) {
        return rsRes;
    }

    if (hwnd_ != nullptr) {
        auto scRes = createSwapchainResources(hwnd_);
        if (!scRes) {
            return scRes;
        }
    } else {
        auto offRes = createOffscreenFallbackTarget();
        if (!offRes) {
            return offRes;
        }
    }
    auto dsvRes = createMainDepthBuffers();
    if (!dsvRes) {
        return dsvRes;
    }

    // Reserve SRV slot 0 permanently with a valid 1x1 white fallback texture so
    // unbound texture slots never reference an uninitialized descriptor.
    {
        D3D12_HEAP_PROPERTIES heapProps{};
        heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC fbDesc{};
        fbDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        fbDesc.Width = 1;
        fbDesc.Height = 1;
        fbDesc.DepthOrArraySize = 1;
        fbDesc.MipLevels = 1;
        fbDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        fbDesc.SampleDesc.Count = 1;
        if (FAILED(device_->CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &fbDesc,
                                                   D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                   IID_PPV_ARGS(&fallbackWhiteTex_)))) {
            return Result<void>::err(ErrorCode::PlatformFailure, "Fallback white SRV creation failed");
        }
        const std::uint32_t whitePixel = 0xFFFFFFFFu;
        auto upRes = enqueueUpload(fallbackWhiteTex_.Get(), &whitePixel, 1, 1, 4, false,
                                   D3D12_RESOURCE_STATE_COPY_DEST,
                                   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        if (!upRes) {
            return upRes;
        }
        srvSlotUsed_[0] = true;
        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Texture2D.MipLevels = 1;
        device_->CreateShaderResourceView(fallbackWhiteTex_.Get(), &srvDesc,
                                          srvCpuHeap_->GetCPUDescriptorHandleForHeapStart());
    }

    char logBuf[256];
    std::snprintf(logBuf, sizeof(logBuf), "Initialized Direct3D 12 RHI (%s, %ux%u, vsync=%s)",
                  adapterName_.c_str(), width_, height_, vsync_ ? "true" : "false");
    MATRIX_LOG_INFO("Renderer", logBuf);
    return Result<void>::ok();
}

Result<void> D3D12RHIDevice::createRootSignature() {
    D3D12_DESCRIPTOR_RANGE srvRange{};
    srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    srvRange.NumDescriptors = kTextureSlotsPerDraw;
    srvRange.BaseShaderRegister = 0;
    srvRange.OffsetInDescriptorsFromTableStart = 0;

    D3D12_ROOT_PARAMETER params[5]{};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[0].Descriptor.ShaderRegister = 0;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[1].Descriptor.ShaderRegister = 1;
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[2].Descriptor.ShaderRegister = 2;
    params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[3].DescriptorTable.NumDescriptorRanges = 1;
    params[3].DescriptorTable.pDescriptorRanges = &srvRange;
    params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    params[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[4].Descriptor.ShaderRegister = 3;
    params[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    D3D12_STATIC_SAMPLER_DESC samplers[3]{};
    // s0: Nearest / Point (pixel art)
    samplers[0].Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
    samplers[0].AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[0].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[0].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    samplers[0].MaxLOD = D3D12_FLOAT32_MAX;
    samplers[0].ShaderRegister = 0;
    samplers[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    // s1: Anisotropic linear wrap for crisp 3D surfaces at oblique angles
    samplers[1] = samplers[0];
    samplers[1].Filter = D3D12_FILTER_ANISOTROPIC;
    samplers[1].MaxAnisotropy = 8;
    samplers[1].AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    samplers[1].AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    samplers[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    samplers[1].ShaderRegister = 1;

    // s2: Shadow Comparison PCF
    samplers[2] = samplers[0];
    samplers[2].Filter = D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    samplers[2].AddressU = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    samplers[2].AddressV = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    samplers[2].AddressW = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    samplers[2].BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE;
    samplers[2].ComparisonFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    samplers[2].ShaderRegister = 2;

    D3D12_ROOT_SIGNATURE_DESC rsDesc{};
    rsDesc.NumParameters = 5;
    rsDesc.pParameters = params;
    rsDesc.NumStaticSamplers = 3;
    rsDesc.pStaticSamplers = samplers;
    rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    ComPtr<ID3DBlob> serialized;
    ComPtr<ID3DBlob> errorBlob;
    if (FAILED(D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1,
                                           &serialized, &errorBlob))) {
        std::string msg = "D3D12SerializeRootSignature failed";
        if (errorBlob) {
            msg.append(": ");
            msg.append(static_cast<const char*>(errorBlob->GetBufferPointer()),
                       errorBlob->GetBufferSize());
        }
        return Result<void>::err(ErrorCode::PlatformFailure, std::move(msg));
    }

    if (FAILED(device_->CreateRootSignature(0, serialized->GetBufferPointer(),
                                            serialized->GetBufferSize(),
                                            IID_PPV_ARGS(&rootSignature_)))) {
        return Result<void>::err(ErrorCode::PlatformFailure, "CreateRootSignature failed");
    }
    return Result<void>::ok();
}

Result<void> D3D12RHIDevice::createSwapchainResources(HWND hwnd) {
    DXGI_SWAP_CHAIN_DESC1 scDesc{};
    scDesc.Width = width_;
    scDesc.Height = height_;
    scDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scDesc.SampleDesc.Count = 1;
    scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scDesc.BufferCount = kFramesInFlight;
    scDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;

    ComPtr<IDXGISwapChain1> sc1;
    if (FAILED(factory_->CreateSwapChainForHwnd(cmdQueue_.Get(), hwnd, &scDesc,
                                                nullptr, nullptr, &sc1))) {
        return Result<void>::err(ErrorCode::PlatformFailure, "CreateSwapChainForHwnd failed");
    }
    (void)factory_->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    if (FAILED(sc1.As(&swapchain_))) {
        return Result<void>::err(ErrorCode::PlatformFailure, "Query IDXGISwapChain3 failed");
    }

    for (std::uint32_t i = 0; i < kFramesInFlight; ++i) {
        if (FAILED(swapchain_->GetBuffer(i, IID_PPV_ARGS(&backbuffers_[i])))) {
            return Result<void>::err(ErrorCode::PlatformFailure, "SwapChain::GetBuffer failed");
        }
        D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
        rtv.ptr += static_cast<SIZE_T>(i) * rtvDescSize_;
        device_->CreateRenderTargetView(backbuffers_[i].Get(), nullptr, rtv);
        swapchainStates_[i] = D3D12_RESOURCE_STATE_PRESENT;
    }
    frameIndex_ = swapchain_->GetCurrentBackBufferIndex();
    return Result<void>::ok();
}

Result<void> D3D12RHIDevice::createOffscreenFallbackTarget() {
    D3D12_HEAP_PROPERTIES heapProps{};
    heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC texDesc{};
    texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    texDesc.Width = width_;
    texDesc.Height = height_;
    texDesc.DepthOrArraySize = 1;
    texDesc.MipLevels = 1;
    texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texDesc.SampleDesc.Count = 1;
    texDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

    D3D12_CLEAR_VALUE clearVal{};
    clearVal.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    clearVal.Color[0] = 0.06f;
    clearVal.Color[1] = 0.08f;
    clearVal.Color[2] = 0.11f;
    clearVal.Color[3] = 1.0f;

    for (std::uint32_t i = 0; i < kFramesInFlight; ++i) {
        if (FAILED(device_->CreateCommittedResource(
                &heapProps, D3D12_HEAP_FLAG_NONE, &texDesc,
                D3D12_RESOURCE_STATE_COMMON, &clearVal,
                IID_PPV_ARGS(&offscreenBackbuffers_[i])))) {
            return Result<void>::err(ErrorCode::PlatformFailure,
                                     "Failed to create offscreen D3D12 backbuffer");
        }
        offscreenStates_[i] = D3D12_RESOURCE_STATE_COMMON;
        D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
        rtv.ptr += static_cast<SIZE_T>(i) * rtvDescSize_;
        device_->CreateRenderTargetView(offscreenBackbuffers_[i].Get(), nullptr, rtv);
    }
    return Result<void>::ok();
}

Result<void> D3D12RHIDevice::createMainDepthBuffers() {
    D3D12_HEAP_PROPERTIES heapProps{};
    heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC dDesc{};
    dDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    dDesc.Width = width_;
    dDesc.Height = height_;
    dDesc.DepthOrArraySize = 1;
    dDesc.MipLevels = 1;
    dDesc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    dDesc.SampleDesc.Count = 1;
    dDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

    D3D12_CLEAR_VALUE clearVal{};
    clearVal.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    clearVal.DepthStencil.Depth = 1.0f;
    clearVal.DepthStencil.Stencil = 0;

    for (std::uint32_t i = 0; i < kFramesInFlight; ++i) {
        mainDepthBuffers_[i].Reset();
        if (FAILED(device_->CreateCommittedResource(
                &heapProps, D3D12_HEAP_FLAG_NONE, &dDesc,
                D3D12_RESOURCE_STATE_DEPTH_WRITE, &clearVal,
                IID_PPV_ARGS(&mainDepthBuffers_[i])))) {
            return Result<void>::err(ErrorCode::PlatformFailure, "Failed to create main depth buffer");
        }
        D3D12_CPU_DESCRIPTOR_HANDLE dsv = dsvHeap_->GetCPUDescriptorHandleForHeapStart();
        dsv.ptr += static_cast<SIZE_T>(i) * dsvDescSize_;
        device_->CreateDepthStencilView(mainDepthBuffers_[i].Get(), nullptr, dsv);
    }
    return Result<void>::ok();
}

Result<void> D3D12RHIDevice::resizeSwapchain(std::uint32_t width, std::uint32_t height) {
    if (width == 0 || height == 0) {
        return Result<void>::ok();
    }
    if (width == width_ && height == height_) {
        return Result<void>::ok();
    }

    waitIdle();
    width_ = width;
    height_ = height;

    if (swapchain_) {
        for (auto& bb : backbuffers_) {
            bb.Reset();
        }
        if (FAILED(swapchain_->ResizeBuffers(kFramesInFlight, width_, height_,
                                             DXGI_FORMAT_R8G8B8A8_UNORM, 0))) {
            return Result<void>::err(ErrorCode::PlatformFailure, "SwapChain::ResizeBuffers failed");
        }
        for (std::uint32_t i = 0; i < kFramesInFlight; ++i) {
            if (FAILED(swapchain_->GetBuffer(i, IID_PPV_ARGS(&backbuffers_[i])))) {
                return Result<void>::err(ErrorCode::PlatformFailure, "SwapChain::GetBuffer failed");
            }
            D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
            rtv.ptr += static_cast<SIZE_T>(i) * rtvDescSize_;
            device_->CreateRenderTargetView(backbuffers_[i].Get(), nullptr, rtv);
            swapchainStates_[i] = D3D12_RESOURCE_STATE_PRESENT;
        }
        frameIndex_ = swapchain_->GetCurrentBackBufferIndex();
    } else {
        for (auto& ob : offscreenBackbuffers_) {
            ob.Reset();
        }
        readbackStaging_.Reset();
        readbackStagingBytes_ = 0;
        auto offRes = createOffscreenFallbackTarget();
        if (!offRes) {
            return offRes;
        }
    }
    return createMainDepthBuffers();
}

Result<void> D3D12RHIDevice::enqueueUpload(ID3D12Resource* dest,
                                           const void* srcData,
                                           std::uint32_t width,
                                           std::uint32_t height,
                                           std::size_t rowPitch,
                                           bool isBuffer,
                                           D3D12_RESOURCE_STATES beforeState,
                                           D3D12_RESOURCE_STATES afterState,
                                           std::uint32_t subresourceIndex) {
    if (dest == nullptr || srcData == nullptr || rowPitch == 0u || (!isBuffer && height == 0u)) {
        return Result<void>::err(ErrorCode::InvalidArgument, "Null or empty upload source");
    }
    const std::size_t alignedPitch =
        isBuffer ? rowPitch : alignUp(rowPitch, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);
    const std::size_t stagingBytes = isBuffer ? rowPitch : alignedPitch * height;

    D3D12_HEAP_PROPERTIES upHeap{};
    upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC upDesc{};
    upDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    upDesc.Width = stagingBytes;
    upDesc.Height = 1;
    upDesc.DepthOrArraySize = 1;
    upDesc.MipLevels = 1;
    upDesc.SampleDesc.Count = 1;
    upDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    ComPtr<ID3D12Resource> staging;
    if (FAILED(device_->CreateCommittedResource(&upHeap, D3D12_HEAP_FLAG_NONE, &upDesc,
                                               D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                               IID_PPV_ARGS(&staging)))) {
        return Result<void>::err(ErrorCode::PlatformFailure, "Staging buffer creation failed");
    }

    std::uint8_t* mapped = nullptr;
    D3D12_RANGE rr{0, 0};
    if (FAILED(staging->Map(0, &rr, reinterpret_cast<void**>(&mapped)))) {
        return Result<void>::err(ErrorCode::PlatformFailure, "Staging map failed");
    }
    if (isBuffer) {
        std::memcpy(mapped, srcData, rowPitch);
    } else {
        const auto* srcBytes = static_cast<const std::uint8_t*>(srcData);
        for (std::uint32_t y = 0; y < height; ++y) {
            std::memcpy(mapped + static_cast<std::size_t>(y) * alignedPitch,
                        srcBytes + static_cast<std::size_t>(y) * rowPitch,
                        rowPitch);
        }
    }
    staging->Unmap(0, nullptr);

    PendingUpload up;
    up.dest = dest;
    up.staging = staging;
    up.width = width;
    up.height = height;
    up.rowPitch = rowPitch;
    up.alignedPitch = alignedPitch;
    up.subresourceIndex = subresourceIndex;
    up.isBuffer = isBuffer;
    up.beforeState = beforeState;
    up.afterState = afterState;
    pendingUploads_.push_back(std::move(up));
    return Result<void>::ok();
}

void D3D12RHIDevice::recordPendingUploads() {
    if (pendingUploads_.empty()) {
        return;
    }
    auto& fc = frames_[frameIndex_];
    for (auto& up : pendingUploads_) {
        if (up.beforeState != D3D12_RESOURCE_STATE_COPY_DEST) {
            D3D12_RESOURCE_BARRIER toCopy{};
            toCopy.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            toCopy.Transition.pResource = up.dest.Get();
            toCopy.Transition.StateBefore = up.beforeState;
            toCopy.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
            toCopy.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            cmdList_->ResourceBarrier(1, &toCopy);
        }

        if (up.isBuffer) {
            cmdList_->CopyBufferRegion(up.dest.Get(), 0, up.staging.Get(), 0, up.rowPitch);
        } else {
            D3D12_TEXTURE_COPY_LOCATION dstLoc{};
            dstLoc.pResource = up.dest.Get();
            dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            dstLoc.SubresourceIndex = up.subresourceIndex;

            D3D12_TEXTURE_COPY_LOCATION srcLoc{};
            srcLoc.pResource = up.staging.Get();
            srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            srcLoc.PlacedFootprint.Offset = 0;
            srcLoc.PlacedFootprint.Footprint.Format = up.dest->GetDesc().Format;
            srcLoc.PlacedFootprint.Footprint.Width = up.width;
            srcLoc.PlacedFootprint.Footprint.Height = up.height;
            srcLoc.PlacedFootprint.Footprint.Depth = 1;
            srcLoc.PlacedFootprint.Footprint.RowPitch = static_cast<UINT>(up.alignedPitch);

            cmdList_->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
        }

        if (up.afterState != D3D12_RESOURCE_STATE_COPY_DEST) {
            D3D12_RESOURCE_BARRIER toAfter{};
            toAfter.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            toAfter.Transition.pResource = up.dest.Get();
            toAfter.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
            toAfter.Transition.StateAfter = up.afterState;
            toAfter.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            cmdList_->ResourceBarrier(1, &toAfter);
        }

        fc.retiredResources.push_back(std::move(up.staging));
    }
    pendingUploads_.clear();
}

void D3D12RHIDevice::retireFrameDeletes(FrameContext& fc) noexcept {
    fc.retiredResources.clear();
    fc.retiredPsos.clear();
    for (std::uint32_t slot : fc.retiredSrvSlots) {
        if (slot > 0 && slot < kMaxTextures) {
            srvSlotUsed_[slot] = false;
        }
    }
    fc.retiredSrvSlots.clear();
    for (std::uint32_t slot : fc.retiredRtvSlots) {
        if (slot < kMaxOffscreenRtvs) {
            rtvSlotUsed_[slot] = false;
        }
    }
    fc.retiredRtvSlots.clear();
    for (std::uint32_t slot : fc.retiredDsvSlots) {
        if (slot < kMaxOffscreenDsvs) {
            dsvSlotUsed_[slot] = false;
        }
    }
    fc.retiredDsvSlots.clear();
}

Result<BufferHandle> D3D12RHIDevice::createBuffer(const BufferDesc& desc) {
    if (desc.sizeBytes == 0) {
        return Result<BufferHandle>::err(ErrorCode::InvalidArgument, "Buffer sizeBytes must be > 0");
    }

    D3DBuffer buf;
    buf.usage = desc.usage;
    buf.sizeBytes = (desc.usage == BufferUsage::Constant) ? alignUp(desc.sizeBytes, 256u) : desc.sizeBytes;
    buf.dynamic = desc.dynamic;

    if (!desc.dynamic) {
        D3D12_HEAP_PROPERTIES heapProps{};
        heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC rDesc{};
        rDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rDesc.Width = buf.sizeBytes;
        rDesc.Height = 1;
        rDesc.DepthOrArraySize = 1;
        rDesc.MipLevels = 1;
        rDesc.SampleDesc.Count = 1;
        rDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        const D3D12_RESOURCE_STATES initialState =
            (desc.initialData != nullptr) ? D3D12_RESOURCE_STATE_COPY_DEST
                                          : D3D12_RESOURCE_STATE_COMMON;
        if (FAILED(device_->CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &rDesc,
                                                   initialState, nullptr,
                                                   IID_PPV_ARGS(&buf.staticResource)))) {
            return Result<BufferHandle>::err(ErrorCode::PlatformFailure,
                                             "Failed to create static D3D12 buffer");
        }
        if (desc.initialData != nullptr) {
            const D3D12_RESOURCE_STATES afterState =
                (desc.usage == BufferUsage::Index)
                    ? D3D12_RESOURCE_STATE_INDEX_BUFFER
                    : D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
            auto upRes = enqueueUpload(buf.staticResource.Get(), desc.initialData,
                                       static_cast<std::uint32_t>(desc.sizeBytes), 1,
                                       desc.sizeBytes, true, D3D12_RESOURCE_STATE_COPY_DEST, afterState);
            if (!upRes) {
                return Result<BufferHandle>::err(upRes.error());
            }
        }
        buf.activeGpuAddress = buf.staticResource->GetGPUVirtualAddress();
        buf.activeSizeBytes = static_cast<std::uint32_t>(buf.sizeBytes);
        gpuMemoryBytes_ += buf.sizeBytes;
    }

    const auto [id, gen] = buffers_.insert(std::move(buf));
    return Result<BufferHandle>::ok(BufferHandle{id, gen});
}

Result<void> D3D12RHIDevice::updateBuffer(BufferHandle handle,
                                          std::size_t offsetBytes,
                                          const void* data,
                                          std::size_t sizeBytes) {
    auto* buf = buffers_.get(handle.id, handle.generation);
    if (buf == nullptr) {
        return Result<void>::err(ErrorCode::InvalidArgument, "Invalid BufferHandle");
    }
    if (!buf->dynamic) {
        return Result<void>::err(ErrorCode::InvalidState, "Cannot update static buffer via upload ring");
    }
    if (data == nullptr || sizeBytes == 0 || offsetBytes > buf->sizeBytes ||
        sizeBytes > buf->sizeBytes - offsetBytes) {
        return Result<void>::err(ErrorCode::InvalidArgument, "Dynamic buffer update out of bounds");
    }

    auto& fc = frames_[frameIndex_];
    const std::size_t align = (buf->usage == BufferUsage::Constant) ? 256u : 16u;
    const std::size_t allocSize = alignUp(sizeBytes, align);
    const std::size_t alignedOffset = alignUp(fc.uploadOffset, align);

    if (allocSize < sizeBytes || alignedOffset > kUploadRingBytesPerFrame ||
        allocSize > kUploadRingBytesPerFrame - alignedOffset) {
        return Result<void>::err(ErrorCode::InternalError,
                                 "D3D12 per-frame upload ring buffer exhausted");
    }

    std::memcpy(fc.uploadMapped + alignedOffset, data, sizeBytes);
    fc.uploadOffset = alignedOffset + allocSize;

    buf->activeGpuAddress = fc.uploadBuffer->GetGPUVirtualAddress() + alignedOffset;
    buf->activeSizeBytes = static_cast<std::uint32_t>(sizeBytes);
    return Result<void>::ok();
}

void D3D12RHIDevice::destroyBuffer(BufferHandle handle) noexcept {
    D3DBuffer removed;
    if (buffers_.remove(handle.id, handle.generation, &removed)) {
        if (!removed.dynamic) {
            gpuMemoryBytes_ -= removed.sizeBytes;
            if (removed.staticResource) {
                frames_[frameIndex_].retiredResources.push_back(std::move(removed.staticResource));
            }
        }
    }
}

Result<TextureHandle> D3D12RHIDevice::createTexture(const TextureDesc& desc) {
    if (desc.width == 0 || desc.height == 0 ||
        desc.width > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
        desc.height > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION) {
        return Result<TextureHandle>::err(ErrorCode::InvalidArgument,
                                          "Texture dimensions must be within [1, 16384]");
    }

    std::uint32_t srvSlot = UINT32_MAX;
    for (std::uint32_t i = 1; i < kMaxTextures; ++i) {
        if (!srvSlotUsed_[i]) {
            srvSlot = i;
            break;
        }
    }
    if (srvSlot == UINT32_MAX) {
        return Result<TextureHandle>::err(ErrorCode::InternalError, "Maximum D3D12 texture slots reached");
    }

    const bool isDepth = (desc.format == TextureFormat::Depth32F);
    std::uint32_t rtvSlot = UINT32_MAX;
    std::uint32_t dsvSlot = UINT32_MAX;
    if (isDepth) {
        for (std::uint32_t i = 0; i < kMaxOffscreenDsvs; ++i) {
            if (!dsvSlotUsed_[i]) {
                dsvSlot = i;
                break;
            }
        }
        if (dsvSlot == UINT32_MAX) {
            return Result<TextureHandle>::err(ErrorCode::InternalError, "Maximum offscreen DSV slots reached");
        }
    } else if (desc.renderTarget) {
        for (std::uint32_t i = 0; i < kMaxOffscreenRtvs; ++i) {
            if (!rtvSlotUsed_[i]) {
                rtvSlot = i;
                break;
            }
        }
        if (rtvSlot == UINT32_MAX) {
            return Result<TextureHandle>::err(ErrorCode::InternalError, "Maximum offscreen RTV slots reached");
        }
    }

    const bool canGenerateMips =
        !isDepth && !desc.renderTarget && desc.initialData != nullptr &&
        (desc.format == TextureFormat::RGBA8Unorm || desc.format == TextureFormat::BGRA8Unorm) &&
        (desc.width > 1u || desc.height > 1u);
    std::uint32_t mipCount = 1u;
    if (canGenerateMips) {
        std::uint32_t mw = desc.width;
        std::uint32_t mh = desc.height;
        while ((mw > 1u || mh > 1u) && mipCount < 16u) {
            mw = std::max(1u, mw / 2u);
            mh = std::max(1u, mh / 2u);
            ++mipCount;
        }
    }

    D3D12_HEAP_PROPERTIES heapProps{};
    heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC rDesc{};
    rDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rDesc.Width = desc.width;
    rDesc.Height = desc.height;
    rDesc.DepthOrArraySize = 1;
    rDesc.MipLevels = static_cast<UINT16>(mipCount);
    rDesc.Format = toDxgiFormat(desc.format);
    rDesc.SampleDesc.Count = 1;
    if (isDepth) {
        rDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    } else if (desc.renderTarget) {
        rDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    }

    D3D12_CLEAR_VALUE clearVal{};
    if (isDepth) {
        clearVal.Format = DXGI_FORMAT_D32_FLOAT;
        clearVal.DepthStencil.Depth = 1.0f;
        clearVal.DepthStencil.Stencil = 0;
    } else {
        clearVal.Format = rDesc.Format;
        clearVal.Color[3] = 1.0f;
    }

    D3DTexture tex;
    tex.width = desc.width;
    tex.height = desc.height;
    tex.format = desc.format;
    tex.renderTarget = desc.renderTarget && !isDepth;
    tex.depthTexture = isDepth;
    tex.byteSize = static_cast<std::size_t>(desc.width) * desc.height * bytesPerPixel(desc.format);
    tex.srvSlot = srvSlot;
    tex.rtvSlot = rtvSlot;
    tex.dsvSlot = dsvSlot;

    const D3D12_RESOURCE_STATES initState =
        (!isDepth && desc.initialData != nullptr) ? D3D12_RESOURCE_STATE_COPY_DEST
                                                  : D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    if (FAILED(device_->CreateCommittedResource(
            &heapProps, D3D12_HEAP_FLAG_NONE, &rDesc, initState,
            (isDepth || desc.renderTarget) ? &clearVal : nullptr, IID_PPV_ARGS(&tex.resource)))) {
        return Result<TextureHandle>::err(ErrorCode::PlatformFailure, "CreateCommittedResource(texture) failed");
    }

    if (!isDepth && desc.initialData != nullptr) {
        const std::size_t bpp = bytesPerPixel(desc.format);
        if (mipCount <= 1u) {
            const std::size_t rowPitch = static_cast<std::size_t>(desc.width) * bpp;
            auto upRes = enqueueUpload(tex.resource.Get(), desc.initialData,
                                       desc.width, desc.height, rowPitch, false,
                                       D3D12_RESOURCE_STATE_COPY_DEST,
                                       D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                       0u);
            if (!upRes) {
                return Result<TextureHandle>::err(upRes.error());
            }
        } else {
            const auto* baseBytes = static_cast<const std::uint8_t*>(desc.initialData);
            std::vector<std::uint8_t> prevMip(baseBytes, baseBytes + static_cast<std::size_t>(desc.width) * desc.height * 4u);
            std::uint32_t curW = desc.width;
            std::uint32_t curH = desc.height;
            auto up0 = enqueueUpload(tex.resource.Get(), prevMip.data(), curW, curH,
                                     static_cast<std::size_t>(curW) * 4u, false,
                                     D3D12_RESOURCE_STATE_COPY_DEST,
                                     D3D12_RESOURCE_STATE_COPY_DEST, 0u);
            if (!up0) {
                return Result<TextureHandle>::err(up0.error());
            }
            for (std::uint32_t mip = 1u; mip < mipCount; ++mip) {
                const std::uint32_t nextW = std::max(1u, curW / 2u);
                const std::uint32_t nextH = std::max(1u, curH / 2u);
                std::vector<std::uint8_t> nextMip(static_cast<std::size_t>(nextW) * nextH * 4u);
                for (std::uint32_t y = 0; y < nextH; ++y) {
                    const std::uint32_t sy0 = std::min(curH - 1u, y * 2u);
                    const std::uint32_t sy1 = std::min(curH - 1u, y * 2u + 1u);
                    for (std::uint32_t x = 0; x < nextW; ++x) {
                        const std::uint32_t sx0 = std::min(curW - 1u, x * 2u);
                        const std::uint32_t sx1 = std::min(curW - 1u, x * 2u + 1u);
                        const std::size_t i00 = (static_cast<std::size_t>(sy0) * curW + sx0) * 4u;
                        const std::size_t i10 = (static_cast<std::size_t>(sy0) * curW + sx1) * 4u;
                        const std::size_t i01 = (static_cast<std::size_t>(sy1) * curW + sx0) * 4u;
                        const std::size_t i11 = (static_cast<std::size_t>(sy1) * curW + sx1) * 4u;
                        const std::size_t dstIdx = (static_cast<std::size_t>(y) * nextW + x) * 4u;
                        for (std::size_t ch = 0; ch < 4u; ++ch) {
                            const std::uint32_t sum =
                                static_cast<std::uint32_t>(prevMip[i00 + ch]) +
                                static_cast<std::uint32_t>(prevMip[i10 + ch]) +
                                static_cast<std::uint32_t>(prevMip[i01 + ch]) +
                                static_cast<std::uint32_t>(prevMip[i11 + ch]);
                            nextMip[dstIdx + ch] = static_cast<std::uint8_t>((sum + 2u) >> 2u);
                        }
                    }
                }
                const D3D12_RESOURCE_STATES after =
                    (mip + 1u == mipCount) ? D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE
                                           : D3D12_RESOURCE_STATE_COPY_DEST;
                auto upM = enqueueUpload(tex.resource.Get(), nextMip.data(), nextW, nextH,
                                         static_cast<std::size_t>(nextW) * 4u, false,
                                         D3D12_RESOURCE_STATE_COPY_DEST, after, mip);
                if (!upM) {
                    return Result<TextureHandle>::err(upM.error());
                }
                tex.byteSize += nextMip.size();
                prevMip = std::move(nextMip);
                curW = nextW;
                curH = nextH;
            }
        }
    }
    tex.currentState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

    srvSlotUsed_[srvSlot] = true;
    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.Format = isDepth ? DXGI_FORMAT_R32_FLOAT : rDesc.Format;
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = mipCount;

    D3D12_CPU_DESCRIPTOR_HANDLE cpuSrv = srvCpuHeap_->GetCPUDescriptorHandleForHeapStart();
    cpuSrv.ptr += static_cast<SIZE_T>(srvSlot) * srvDescSize_;
    device_->CreateShaderResourceView(tex.resource.Get(), &srvDesc, cpuSrv);

    if (isDepth) {
        dsvSlotUsed_[dsvSlot] = true;
        D3D12_DEPTH_STENCIL_VIEW_DESC dsvView{};
        dsvView.Format = DXGI_FORMAT_D32_FLOAT;
        dsvView.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        D3D12_CPU_DESCRIPTOR_HANDLE cpuDsv = dsvHeap_->GetCPUDescriptorHandleForHeapStart();
        cpuDsv.ptr += static_cast<SIZE_T>(kFramesInFlight + dsvSlot) * dsvDescSize_;
        device_->CreateDepthStencilView(tex.resource.Get(), &dsvView, cpuDsv);
    } else if (desc.renderTarget) {
        rtvSlotUsed_[rtvSlot] = true;
        D3D12_CPU_DESCRIPTOR_HANDLE cpuRtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
        cpuRtv.ptr += static_cast<SIZE_T>(kFramesInFlight + rtvSlot) * rtvDescSize_;
        device_->CreateRenderTargetView(tex.resource.Get(), nullptr, cpuRtv);
    }

    gpuMemoryBytes_ += tex.byteSize;
    const auto [id, gen] = textures_.insert(std::move(tex));
    return Result<TextureHandle>::ok(TextureHandle{id, gen});
}

Result<void> D3D12RHIDevice::updateTexture(TextureHandle handle,
                                           const void* data,
                                           std::size_t sizeBytes) {
    auto* tex = textures_.get(handle.id, handle.generation);
    if (tex == nullptr) {
        return Result<void>::err(ErrorCode::InvalidArgument, "Invalid TextureHandle");
    }
    if (data == nullptr || sizeBytes < tex->byteSize) {
        return Result<void>::err(ErrorCode::InvalidArgument, "Invalid texture upload data");
    }
    const std::size_t rowPitch = static_cast<std::size_t>(tex->width) * bytesPerPixel(tex->format);
    auto res = enqueueUpload(tex->resource.Get(), data, tex->width, tex->height,
                             rowPitch, false, tex->currentState,
                             D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    if (res) {
        tex->currentState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    }
    return res;
}

void D3D12RHIDevice::destroyTexture(TextureHandle handle) noexcept {
    D3DTexture removed;
    if (textures_.remove(handle.id, handle.generation, &removed)) {
        if (removed.resource) {
            frames_[frameIndex_].retiredResources.push_back(std::move(removed.resource));
        }
        if (removed.srvSlot > 0 && removed.srvSlot < kMaxTextures) {
            frames_[frameIndex_].retiredSrvSlots.push_back(removed.srvSlot);
        }
        if (removed.rtvSlot < kMaxOffscreenRtvs) {
            frames_[frameIndex_].retiredRtvSlots.push_back(removed.rtvSlot);
        }
        if (removed.dsvSlot < kMaxOffscreenDsvs) {
            frames_[frameIndex_].retiredDsvSlots.push_back(removed.dsvSlot);
        }
        gpuMemoryBytes_ -= removed.byteSize;
    }
}

Result<ShaderHandle> D3D12RHIDevice::createShader(const ShaderDesc& desc) {
    const std::uint64_t key = ShaderCache::computeKey(
        desc.vertexSource, desc.pixelSource, desc.vertexEntry, desc.pixelEntry);

    if (const auto* cached = shaderCache_.find(key)) {
        D3DShader sh;
        sh.vsBytecode = cached->vertexBytecode;
        sh.psBytecode = cached->pixelBytecode;
        const auto [id, gen] = shaders_.insert(std::move(sh));
        return Result<ShaderHandle>::ok(ShaderHandle{id, gen});
    }

    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#if !defined(NDEBUG)
    flags |= D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#else
    flags |= D3DCOMPILE_OPTIMIZATION_LEVEL3;
#endif

    ComPtr<ID3DBlob> vsBlob;
    ComPtr<ID3DBlob> psBlob;
    ComPtr<ID3DBlob> errBlob;

    if (FAILED(D3DCompile(desc.vertexSource.data(), desc.vertexSource.size(), "MatrixVS",
                          nullptr, nullptr, desc.vertexEntry.c_str(), "vs_5_0",
                          flags, 0, &vsBlob, &errBlob))) {
        std::string msg = "HLSL vertex shader compile error";
        if (errBlob) {
            msg.append(": ");
            msg.append(static_cast<const char*>(errBlob->GetBufferPointer()),
                       errBlob->GetBufferSize());
        }
        return Result<ShaderHandle>::err(ErrorCode::PlatformFailure, std::move(msg));
    }

    errBlob.Reset();
    if (FAILED(D3DCompile(desc.pixelSource.data(), desc.pixelSource.size(), "MatrixPS",
                          nullptr, nullptr, desc.pixelEntry.c_str(), "ps_5_0",
                          flags, 0, &psBlob, &errBlob))) {
        std::string msg = "HLSL pixel shader compile error";
        if (errBlob) {
            msg.append(": ");
            msg.append(static_cast<const char*>(errBlob->GetBufferPointer()),
                       errBlob->GetBufferSize());
        }
        return Result<ShaderHandle>::err(ErrorCode::PlatformFailure, std::move(msg));
    }

    CachedShaderBlob cached;
    cached.hash = key;
    cached.vertexBytecode.resize(vsBlob->GetBufferSize());
    std::memcpy(cached.vertexBytecode.data(), vsBlob->GetBufferPointer(), vsBlob->GetBufferSize());
    cached.pixelBytecode.resize(psBlob->GetBufferSize());
    std::memcpy(cached.pixelBytecode.data(), psBlob->GetBufferPointer(), psBlob->GetBufferSize());
    shaderCache_.insert(cached);

    D3DShader sh;
    sh.vsBytecode = std::move(cached.vertexBytecode);
    sh.psBytecode = std::move(cached.pixelBytecode);
    const auto [id, gen] = shaders_.insert(std::move(sh));
    return Result<ShaderHandle>::ok(ShaderHandle{id, gen});
}

void D3D12RHIDevice::destroyShader(ShaderHandle handle) noexcept {
    (void)shaders_.remove(handle.id, handle.generation);
}

Result<PipelineHandle> D3D12RHIDevice::createPipeline(const PipelineDesc& desc) {
    const auto* sh = shaders_.get(desc.shader.id, desc.shader.generation);
    if (sh == nullptr) {
        return Result<PipelineHandle>::err(ErrorCode::InvalidArgument, "Invalid ShaderHandle");
    }

    std::vector<D3D12_INPUT_ELEMENT_DESC> inputElems;
    inputElems.reserve(desc.attributeCount);
    for (std::uint32_t i = 0; i < desc.attributeCount; ++i) {
        const auto& a = desc.attributes[i];
        D3D12_INPUT_ELEMENT_DESC elem{};
        elem.SemanticName = a.semanticName;
        elem.SemanticIndex = a.semanticIndex;
        elem.Format = toDxgiVertexFormat(a.format);
        elem.InputSlot = 0;
        elem.AlignedByteOffset = a.offset;
        elem.InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
        inputElems.push_back(elem);
    }

    D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
    psoDesc.pRootSignature = rootSignature_.Get();
    psoDesc.VS = {sh->vsBytecode.data(), sh->vsBytecode.size()};
    if (!desc.depthOnly && !sh->psBytecode.empty()) {
        psoDesc.PS = {sh->psBytecode.data(), sh->psBytecode.size()};
    }
    psoDesc.InputLayout = {inputElems.data(), static_cast<UINT>(inputElems.size())};
    psoDesc.PrimitiveTopologyType = (desc.topology == PrimitiveTopology::LineList)
                                        ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE
                                        : D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    psoDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    if (desc.cullMode == CullMode::Back) {
        psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;
    } else if (desc.cullMode == CullMode::Front) {
        psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_FRONT;
    } else {
        psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    }
    psoDesc.RasterizerState.FrontCounterClockwise = FALSE;
    psoDesc.RasterizerState.DepthClipEnable = (desc.depthTest || desc.depthOnly) ? TRUE : FALSE;
    if (desc.depthOnly) {
        psoDesc.RasterizerState.DepthBias = 100;
        psoDesc.RasterizerState.SlopeScaledDepthBias = 1.5f;
    }

    psoDesc.DepthStencilState.DepthEnable = (desc.depthTest || desc.depthOnly) ? TRUE : FALSE;
    psoDesc.DepthStencilState.DepthWriteMask =
        (desc.depthWrite || desc.depthOnly) ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
    psoDesc.DepthStencilState.DepthFunc = toD3DCompare(desc.depthCompare);
    psoDesc.DepthStencilState.StencilEnable = FALSE;
    psoDesc.SampleMask = UINT_MAX;
    if (desc.depthOnly) {
        psoDesc.NumRenderTargets = 0;
        psoDesc.RTVFormats[0] = DXGI_FORMAT_UNKNOWN;
        psoDesc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    } else {
        psoDesc.NumRenderTargets = 1;
        psoDesc.RTVFormats[0] = toDxgiFormat(desc.colorFormat);
        psoDesc.DSVFormat = desc.depthTest ? DXGI_FORMAT_D24_UNORM_S8_UINT : DXGI_FORMAT_UNKNOWN;
    }
    psoDesc.SampleDesc.Count = 1;

    auto& rtBlend = psoDesc.BlendState.RenderTarget[0];
    rtBlend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    if (!desc.depthOnly && desc.blendMode == BlendMode::AlphaBlend) {
        rtBlend.BlendEnable = TRUE;
        rtBlend.SrcBlend = D3D12_BLEND_SRC_ALPHA;
        rtBlend.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        rtBlend.BlendOp = D3D12_BLEND_OP_ADD;
        rtBlend.SrcBlendAlpha = D3D12_BLEND_ONE;
        rtBlend.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
        rtBlend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    } else if (!desc.depthOnly && desc.blendMode == BlendMode::Additive) {
        rtBlend.BlendEnable = TRUE;
        rtBlend.SrcBlend = D3D12_BLEND_SRC_ALPHA;
        rtBlend.DestBlend = D3D12_BLEND_ONE;
        rtBlend.BlendOp = D3D12_BLEND_OP_ADD;
        rtBlend.SrcBlendAlpha = D3D12_BLEND_ONE;
        rtBlend.DestBlendAlpha = D3D12_BLEND_ONE;
        rtBlend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    }

    D3DPipeline pso;
    pso.topology = (desc.topology == PrimitiveTopology::LineList)
                       ? D3D_PRIMITIVE_TOPOLOGY_LINELIST
                       : D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    if (FAILED(device_->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&pso.pso)))) {
        return Result<PipelineHandle>::err(ErrorCode::PlatformFailure,
                                           "CreateGraphicsPipelineState failed");
    }
    const auto [id, gen] = pipelines_.insert(std::move(pso));
    return Result<PipelineHandle>::ok(PipelineHandle{id, gen});
}

void D3D12RHIDevice::destroyPipeline(PipelineHandle handle) noexcept {
    D3DPipeline removed;
    if (pipelines_.remove(handle.id, handle.generation, &removed)) {
        if (removed.pso) {
            frames_[frameIndex_].retiredPsos.push_back(std::move(removed.pso));
        }
    }
}

void D3D12RHIDevice::transitionResource(ID3D12Resource* res,
                                        D3D12_RESOURCE_STATES& currentState,
                                        D3D12_RESOURCE_STATES targetState) {
    if (currentState == targetState) {
        return;
    }
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = res;
    b.Transition.StateBefore = currentState;
    b.Transition.StateAfter = targetState;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    cmdList_->ResourceBarrier(1, &b);
    currentState = targetState;
}

Result<void> D3D12RHIDevice::beginFrame() {
    if (inFrame_) {
        return Result<void>::err(ErrorCode::InvalidState, "beginFrame called twice without endFrame");
    }

    if (swapchain_) {
        frameIndex_ = swapchain_->GetCurrentBackBufferIndex();
    } else {
        frameIndex_ = (frameIndex_ + 1u) % kFramesInFlight;
    }

    auto& fc = frames_[frameIndex_];
    waitForFenceValue(fc.fenceValue);
    retireFrameDeletes(fc);

    // Read back GPU timestamps from this frame slot's previous execution
    double gpuMs = 0.0;
    if (timestampReadback_ && gpuTimestampFreq_ > 0 && fc.fenceValue > 0) {
        std::uint64_t* data = nullptr;
        const SIZE_T offset = static_cast<SIZE_T>(frameIndex_) * 2 * sizeof(std::uint64_t);
        D3D12_RANGE rr{offset, offset + 2 * sizeof(std::uint64_t)};
        if (SUCCEEDED(timestampReadback_->Map(0, &rr, reinterpret_cast<void**>(&data)))) {
            const std::uint64_t t0 = data[frameIndex_ * 2];
            const std::uint64_t t1 = data[frameIndex_ * 2 + 1];
            D3D12_RANGE wr{0, 0};
            timestampReadback_->Unmap(0, &wr);
            if (t1 >= t0) {
                gpuMs = static_cast<double>(t1 - t0) * 1000.0 /
                        static_cast<double>(gpuTimestampFreq_);
            }
        }
    }

    fc.cmdAllocator->Reset();
    fc.uploadOffset = 0;
    fc.srvRingOffset = 0;
    srvRingWarned_ = false;

    if (FAILED(cmdList_->Reset(fc.cmdAllocator.Get(), nullptr))) {
        return Result<void>::err(ErrorCode::PlatformFailure, "CommandList::Reset failed");
    }

    recordPendingUploads();

    ID3D12DescriptorHeap* heaps[] = {srvGpuHeap_.Get()};
    cmdList_->SetDescriptorHeaps(1, heaps);
    cmdList_->SetGraphicsRootSignature(rootSignature_.Get());
    cmdList_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    if (timestampHeap_) {
        cmdList_->EndQuery(timestampHeap_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, frameIndex_ * 2);
    }

    boundTextures_.fill(TextureHandle{});
    srvTableDirty_ = true;
    inFrame_ = true;

    frameStats_ = RHIStats{};
    frameStats_.activeBuffers = buffers_.activeCount;
    frameStats_.activeTextures = textures_.activeCount;
    frameStats_.gpuMemoryBytes = gpuMemoryBytes_;
    frameStats_.gpuFrameTimeMs = gpuMs;

    return Result<void>::ok();
}

Result<void> D3D12RHIDevice::beginRenderPass(const RenderPassDesc& desc) {
    if (!inFrame_ || inRenderPass_) {
        return Result<void>::err(ErrorCode::InvalidState, "Invalid state for beginRenderPass");
    }
    if (!pendingUploads_.empty()) {
        recordPendingUploads();
    }

    activeRenderTarget_ = desc.renderTarget;
    activeDepthTarget_ = desc.depthTarget;

    if (desc.depthTarget.isValid()) {
        auto* dTex = textures_.get(desc.depthTarget.id, desc.depthTarget.generation);
        if (dTex == nullptr || !dTex->depthTexture) {
            return Result<void>::err(ErrorCode::InvalidArgument, "Invalid depthTarget texture");
        }
        transitionResource(dTex->resource.Get(), dTex->currentState, D3D12_RESOURCE_STATE_DEPTH_WRITE);
        D3D12_CPU_DESCRIPTOR_HANDLE dsv = dsvHeap_->GetCPUDescriptorHandleForHeapStart();
        dsv.ptr += static_cast<SIZE_T>(kFramesInFlight + dTex->dsvSlot) * dsvDescSize_;
        cmdList_->OMSetRenderTargets(0, nullptr, FALSE, &dsv);
        if (desc.clearDepth) {
            cmdList_->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, desc.depthClearValue, 0, 0, nullptr);
        }
        inRenderPass_ = true;
        return Result<void>::ok();
    }

    D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
    if (desc.renderTarget.isValid()) {
        auto* tex = textures_.get(desc.renderTarget.id, desc.renderTarget.generation);
        if (tex == nullptr || !tex->renderTarget) {
            return Result<void>::err(ErrorCode::InvalidArgument, "Invalid offscreen renderTarget");
        }
        transitionResource(tex->resource.Get(), tex->currentState, D3D12_RESOURCE_STATE_RENDER_TARGET);
        rtv.ptr += static_cast<SIZE_T>(kFramesInFlight + tex->rtvSlot) * rtvDescSize_;
    } else {
        ID3D12Resource* bb = swapchain_ ? backbuffers_[frameIndex_].Get() : offscreenBackbuffers_[frameIndex_].Get();
        D3D12_RESOURCE_STATES& stateRef =
            swapchain_ ? swapchainStates_[frameIndex_] : offscreenStates_[frameIndex_];
        transitionResource(bb, stateRef, D3D12_RESOURCE_STATE_RENDER_TARGET);
        rtv.ptr += static_cast<SIZE_T>(frameIndex_) * rtvDescSize_;
    }

    if (desc.enableDepth) {
        D3D12_CPU_DESCRIPTOR_HANDLE dsv = dsvHeap_->GetCPUDescriptorHandleForHeapStart();
        dsv.ptr += static_cast<SIZE_T>(frameIndex_) * dsvDescSize_;
        cmdList_->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
        if (desc.clearDepth) {
            cmdList_->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL,
                                            desc.depthClearValue, 0, 0, nullptr);
        }
    } else {
        cmdList_->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    }
    if (desc.clear) {
        cmdList_->ClearRenderTargetView(rtv, desc.clearColor, 0, nullptr);
    }

    inRenderPass_ = true;
    return Result<void>::ok();
}

void D3D12RHIDevice::setViewport(float x, float y, float width, float height) {
    D3D12_VIEWPORT vp{x, y, std::max(1.0f, width), std::max(1.0f, height), 0.0f, 1.0f};
    cmdList_->RSSetViewports(1, &vp);
}

void D3D12RHIDevice::setScissor(std::int32_t x, std::int32_t y,
                                std::uint32_t width, std::uint32_t height) {
    D3D12_RECT rect{x, y, x + static_cast<LONG>(std::max(1u, width)),
                    y + static_cast<LONG>(std::max(1u, height))};
    cmdList_->RSSetScissorRects(1, &rect);
}

void D3D12RHIDevice::setPipeline(PipelineHandle pipeline) {
    if (const auto* pso = pipelines_.get(pipeline.id, pipeline.generation)) {
        cmdList_->SetPipelineState(pso->pso.Get());
        cmdList_->IASetPrimitiveTopology(pso->topology);
        ++frameStats_.pipelineBinds;
    }
}

void D3D12RHIDevice::setVertexBuffer(BufferHandle buffer, std::uint32_t strideBytes) {
    if (const auto* buf = buffers_.get(buffer.id, buffer.generation)) {
        D3D12_VERTEX_BUFFER_VIEW view{};
        view.BufferLocation = buf->activeGpuAddress;
        view.SizeInBytes = buf->activeSizeBytes;
        view.StrideInBytes = strideBytes;
        cmdList_->IASetVertexBuffers(0, 1, &view);
    }
}

void D3D12RHIDevice::setIndexBuffer(BufferHandle buffer) {
    if (const auto* buf = buffers_.get(buffer.id, buffer.generation)) {
        D3D12_INDEX_BUFFER_VIEW view{};
        view.BufferLocation = buf->activeGpuAddress;
        view.SizeInBytes = buf->activeSizeBytes;
        view.Format = DXGI_FORMAT_R32_UINT;
        cmdList_->IASetIndexBuffer(&view);
    }
}

void D3D12RHIDevice::setConstantBuffer(std::uint32_t slot, BufferHandle buffer) {
    if (slot >= 4u) {
        return;
    }
    const UINT rootParam = (slot == 3u) ? 4u : static_cast<UINT>(slot);
    if (const auto* buf = buffers_.get(buffer.id, buffer.generation)) {
        cmdList_->SetGraphicsRootConstantBufferView(rootParam, buf->activeGpuAddress);
    }
}

void D3D12RHIDevice::bindTexture(std::uint32_t slot, TextureHandle texture) {
    if (slot >= kTextureSlotsPerDraw) {
        return;
    }
    if (boundTextures_[slot] != texture) {
        boundTextures_[slot] = texture;
        srvTableDirty_ = true;
        ++frameStats_.textureBinds;
    }
}

void D3D12RHIDevice::flushSrvTableIfNeeded() {
    if (!srvTableDirty_) {
        return;
    }
    auto& fc = frames_[frameIndex_];
    if (fc.srvRingOffset + kTextureSlotsPerDraw > kSrvRingPerFrame) {
        if (!srvRingWarned_) {
            srvRingWarned_ = true;
            MATRIX_LOG_WARN("Renderer", "D3D12 SRV ring capacity exceeded in a single frame");
        }
        return;
    }

    const std::uint32_t gpuBaseIdx = frameIndex_ * kSrvRingPerFrame + fc.srvRingOffset;
    D3D12_CPU_DESCRIPTOR_HANDLE dstCpu = srvGpuHeap_->GetCPUDescriptorHandleForHeapStart();
    dstCpu.ptr += static_cast<SIZE_T>(gpuBaseIdx) * srvDescSize_;
    D3D12_GPU_DESCRIPTOR_HANDLE dstGpu = srvGpuHeap_->GetGPUDescriptorHandleForHeapStart();
    dstGpu.ptr += static_cast<SIZE_T>(gpuBaseIdx) * srvDescSize_;

    // Fallback to slot 0 texture if any slot is unbound
    std::uint32_t fallbackSrvSlot = 0;
    if (const auto* t0 = textures_.get(boundTextures_[0].id, boundTextures_[0].generation)) {
        fallbackSrvSlot = t0->srvSlot;
    }

    for (std::uint32_t s = 0; s < kTextureSlotsPerDraw; ++s) {
        std::uint32_t srcSlot = fallbackSrvSlot;
        if (const auto* t = textures_.get(boundTextures_[s].id, boundTextures_[s].generation)) {
            srcSlot = t->srvSlot;
        }
        D3D12_CPU_DESCRIPTOR_HANDLE srcCpu = srvCpuHeap_->GetCPUDescriptorHandleForHeapStart();
        srcCpu.ptr += static_cast<SIZE_T>(srcSlot) * srvDescSize_;

        D3D12_CPU_DESCRIPTOR_HANDLE dstSlot = dstCpu;
        dstSlot.ptr += static_cast<SIZE_T>(s) * srvDescSize_;
        device_->CopyDescriptorsSimple(1, dstSlot, srcCpu, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    }

    cmdList_->SetGraphicsRootDescriptorTable(3, dstGpu);
    fc.srvRingOffset += kTextureSlotsPerDraw;
    srvTableDirty_ = false;
}

void D3D12RHIDevice::drawIndexed(std::uint32_t indexCount,
                                 std::uint32_t startIndex,
                                 std::int32_t baseVertex) {
    if (!inRenderPass_ || indexCount == 0) {
        return;
    }
    if (!pendingUploads_.empty()) {
        recordPendingUploads();
    }
    flushSrvTableIfNeeded();
    cmdList_->DrawIndexedInstanced(indexCount, 1, startIndex, baseVertex, 0);
    ++frameStats_.drawCalls;
    frameStats_.indicesSubmitted += indexCount;
    frameStats_.verticesSubmitted += (indexCount / 6u) * 4u;
}

void D3D12RHIDevice::drawIndexedInstanced(std::uint32_t indexCount,
                                          std::uint32_t instanceCount,
                                          std::uint32_t startIndex,
                                          std::int32_t baseVertex,
                                          std::uint32_t startInstance) {
    if (!inRenderPass_ || indexCount == 0 || instanceCount == 0) {
        return;
    }
    if (!pendingUploads_.empty()) {
        recordPendingUploads();
    }
    flushSrvTableIfNeeded();
    cmdList_->DrawIndexedInstanced(indexCount, instanceCount, startIndex, baseVertex, startInstance);
    ++frameStats_.drawCalls;
    frameStats_.indicesSubmitted += static_cast<std::uint64_t>(indexCount) * instanceCount;
}

void D3D12RHIDevice::draw(std::uint32_t vertexCount, std::uint32_t startVertex) {
    if (!inRenderPass_ || vertexCount == 0) {
        return;
    }
    if (!pendingUploads_.empty()) {
        recordPendingUploads();
    }
    flushSrvTableIfNeeded();
    cmdList_->DrawInstanced(vertexCount, 1, startVertex, 0);
    ++frameStats_.drawCalls;
    frameStats_.verticesSubmitted += vertexCount;
}

void D3D12RHIDevice::endRenderPass() {
    if (!inRenderPass_) {
        return;
    }
    if (activeDepthTarget_.isValid()) {
        if (auto* dTex = textures_.get(activeDepthTarget_.id, activeDepthTarget_.generation)) {
            transitionResource(dTex->resource.Get(), dTex->currentState,
                               D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        }
        activeDepthTarget_ = TextureHandle{};
        activeRenderTarget_ = TextureHandle{};
        inRenderPass_ = false;
        return;
    }
    if (activeRenderTarget_.isValid()) {
        if (auto* tex = textures_.get(activeRenderTarget_.id, activeRenderTarget_.generation)) {
            transitionResource(tex->resource.Get(), tex->currentState,
                               D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        }
    } else {
        ID3D12Resource* bb = swapchain_ ? backbuffers_[frameIndex_].Get() : offscreenBackbuffers_[frameIndex_].Get();
        D3D12_RESOURCE_STATES& stateRef =
            swapchain_ ? swapchainStates_[frameIndex_] : offscreenStates_[frameIndex_];
        const D3D12_RESOURCE_STATES after =
            swapchain_ ? D3D12_RESOURCE_STATE_PRESENT : D3D12_RESOURCE_STATE_COMMON;
        transitionResource(bb, stateRef, after);
    }
    activeRenderTarget_ = TextureHandle{};
    inRenderPass_ = false;
}

Result<void> D3D12RHIDevice::endFrame() {
    if (!inFrame_) {
        return Result<void>::err(ErrorCode::InvalidState, "endFrame called without beginFrame");
    }
    if (inRenderPass_) {
        endRenderPass();
    }

    if (timestampHeap_ && timestampReadback_) {
        cmdList_->EndQuery(timestampHeap_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, frameIndex_ * 2 + 1);
        cmdList_->ResolveQueryData(
            timestampHeap_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, frameIndex_ * 2, 2,
            timestampReadback_.Get(),
            static_cast<UINT64>(frameIndex_) * 2 * sizeof(std::uint64_t));
    }

    if (FAILED(cmdList_->Close())) {
        inFrame_ = false;
        return Result<void>::err(ErrorCode::PlatformFailure, "CommandList::Close failed");
    }

    ID3D12CommandList* lists[] = {cmdList_.Get()};
    cmdQueue_->ExecuteCommandLists(1, lists);

    if (swapchain_) {
        const HRESULT hr = swapchain_->Present(vsync_ ? 1u : 0u, 0u);
        if (FAILED(hr)) {
            inFrame_ = false;
            return Result<void>::err(ErrorCode::PlatformFailure, "SwapChain::Present failed");
        }
    }

    const std::uint64_t val = nextFenceValue_++;
    cmdQueue_->Signal(fence_.Get(), val);
    frames_[frameIndex_].fenceValue = val;
    lastPresentedFrameIndex_ = frameIndex_;
    inFrame_ = false;

    lastStats_ = frameStats_;
    lastStats_.activeBuffers = buffers_.activeCount;
    lastStats_.activeTextures = textures_.activeCount;
    lastStats_.gpuMemoryBytes = gpuMemoryBytes_;

    return Result<void>::ok();
}

void D3D12RHIDevice::pushDebugMarker(std::string_view name) noexcept {
    if (cmdList_ && inFrame_ && !name.empty()) {
        std::wstring wname(name.begin(), name.end());
        cmdList_->BeginEvent(0, wname.c_str(), static_cast<UINT>((wname.size() + 1) * sizeof(wchar_t)));
    }
}

void D3D12RHIDevice::popDebugMarker() noexcept {
    if (cmdList_ && inFrame_) {
        cmdList_->EndEvent();
    }
}

void D3D12RHIDevice::waitForFenceValue(std::uint64_t targetValue) noexcept {
    if (targetValue == 0 || !fence_) {
        return;
    }
    if (fence_->GetCompletedValue() < targetValue) {
        fence_->SetEventOnCompletion(targetValue, fenceEvent_);
        WaitForSingleObject(fenceEvent_, INFINITE);
    }
}

void D3D12RHIDevice::waitIdle() noexcept {
    if (!cmdQueue_ || !fence_) {
        return;
    }
    // Drain any queued static resource uploads cleanly before waiting
    if (!inFrame_ && !pendingUploads_.empty() && cmdList_) {
        auto& fc = frames_[frameIndex_];
        waitForFenceValue(fc.fenceValue);
        if (SUCCEEDED(fc.cmdAllocator->Reset()) &&
            SUCCEEDED(cmdList_->Reset(fc.cmdAllocator.Get(), nullptr))) {
            recordPendingUploads();
            if (SUCCEEDED(cmdList_->Close())) {
                ID3D12CommandList* lists[] = {cmdList_.Get()};
                cmdQueue_->ExecuteCommandLists(1, lists);
            }
        }
    }
    const std::uint64_t val = nextFenceValue_++;
    if (SUCCEEDED(cmdQueue_->Signal(fence_.Get(), val))) {
        waitForFenceValue(val);
    }
    for (auto& fc : frames_) {
        retireFrameDeletes(fc);
    }
}

Result<void> D3D12RHIDevice::readbackBackbuffer(std::vector<std::uint8_t>& outRgba,
                                                  std::uint32_t& outWidth,
                                                  std::uint32_t& outHeight) {
    ID3D12Resource* src = swapchain_
                             ? backbuffers_[lastPresentedFrameIndex_].Get()
                             : offscreenBackbuffers_[lastPresentedFrameIndex_].Get();
    if (src == nullptr) {
        return Result<void>::err(ErrorCode::InvalidState, "No backbuffer available for readback");
    }

    const std::size_t rowPitch = static_cast<std::size_t>(width_) * 4u;
    const std::size_t alignedPitch = alignUp(rowPitch, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);
    const std::size_t totalBytes = alignedPitch * height_;

    if (!readbackStaging_ || readbackStagingBytes_ < totalBytes) {
        readbackStaging_.Reset();
        D3D12_HEAP_PROPERTIES rbHeap{};
        rbHeap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC rbDesc{};
        rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rbDesc.Width = totalBytes;
        rbDesc.Height = 1;
        rbDesc.DepthOrArraySize = 1;
        rbDesc.MipLevels = 1;
        rbDesc.SampleDesc.Count = 1;
        rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (FAILED(device_->CreateCommittedResource(&rbHeap, D3D12_HEAP_FLAG_NONE, &rbDesc,
                                                   D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                   IID_PPV_ARGS(&readbackStaging_)))) {
            return Result<void>::err(ErrorCode::PlatformFailure, "Readback staging buffer failed");
        }
        readbackStagingBytes_ = totalBytes;
    }

    if (inFrame_) {
        return Result<void>::err(ErrorCode::InvalidState, "Cannot readback backbuffer mid-frame");
    }

    if (lastReadbackFence_ != 0) {
        waitForFenceValue(lastReadbackFence_);
    }
    readbackCmdAllocator_->Reset();
    cmdList_->Reset(readbackCmdAllocator_.Get(), nullptr);

    D3D12_RESOURCE_STATES& stateRef =
        swapchain_ ? swapchainStates_[lastPresentedFrameIndex_] : offscreenStates_[lastPresentedFrameIndex_];
    const D3D12_RESOURCE_STATES prevState = stateRef;
    transitionResource(src, stateRef, D3D12_RESOURCE_STATE_COPY_SOURCE);

    D3D12_TEXTURE_COPY_LOCATION srcLoc{};
    srcLoc.pResource = src;
    srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    srcLoc.SubresourceIndex = 0;

    D3D12_TEXTURE_COPY_LOCATION dstLoc{};
    dstLoc.pResource = readbackStaging_.Get();
    dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dstLoc.PlacedFootprint.Offset = 0;
    dstLoc.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    dstLoc.PlacedFootprint.Footprint.Width = width_;
    dstLoc.PlacedFootprint.Footprint.Height = height_;
    dstLoc.PlacedFootprint.Footprint.Depth = 1;
    dstLoc.PlacedFootprint.Footprint.RowPitch = static_cast<UINT>(alignedPitch);

    cmdList_->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
    transitionResource(src, stateRef, prevState);
    cmdList_->Close();

    ID3D12CommandList* lists[] = {cmdList_.Get()};
    cmdQueue_->ExecuteCommandLists(1, lists);
    const std::uint64_t rbFence = nextFenceValue_++;
    cmdQueue_->Signal(fence_.Get(), rbFence);
    lastReadbackFence_ = rbFence;
    waitForFenceValue(rbFence);

    std::uint8_t* mapped = nullptr;
    D3D12_RANGE rr{0, totalBytes};
    if (FAILED(readbackStaging_->Map(0, &rr, reinterpret_cast<void**>(&mapped)))) {
        return Result<void>::err(ErrorCode::PlatformFailure, "Readback Map failed");
    }

    outWidth = width_;
    outHeight = height_;
    outRgba.resize(static_cast<std::size_t>(width_) * height_ * 4u);
    for (std::uint32_t y = 0; y < height_; ++y) {
        std::memcpy(outRgba.data() + static_cast<std::size_t>(y) * rowPitch,
                    mapped + static_cast<std::size_t>(y) * alignedPitch,
                    rowPitch);
    }
    D3D12_RANGE wr{0, 0};
    readbackStaging_->Unmap(0, &wr);
    return Result<void>::ok();
}

Result<std::unique_ptr<IRHIDevice>> createD3D12RHIDevice(const DeviceDesc& desc) {
    auto dev = std::make_unique<D3D12RHIDevice>();
    auto initRes = dev->initialize(desc);
    if (!initRes) {
        return Result<std::unique_ptr<IRHIDevice>>::err(initRes.error());
    }
    return Result<std::unique_ptr<IRHIDevice>>::ok(std::move(dev));
}

} // namespace Matrix::RHI

#endif // _WIN32
