#pragma once

#include "matrix/core/result.hpp"
#include "matrix/renderer/rhi_device.hpp"

#include <cstdint>

namespace HorizonCity {

struct PostProcessSettings {
    float exposure = 1.08f;
    float bloomThreshold = 1.05f;
    float bloomIntensity = 0.42f;
    float vignetteStrength = 0.24f;
    float fxaaStrength = 0.85f;
};

/// Multi-pass HDR RGBA16F Bloom (bright-pass + downsample pyramid + additive tent upsample)
/// + ACES Filmic Tone Mapping + Vignette + Edge Anti-Aliasing onto swapchain backbuffer.
class PostProcessPipeline {
public:
    explicit PostProcessPipeline(Matrix::RHI::IRHIDevice& device) noexcept : device_(device) {}
    ~PostProcessPipeline();

    PostProcessPipeline(const PostProcessPipeline&) = delete;
    PostProcessPipeline& operator=(const PostProcessPipeline&) = delete;

    Matrix::Result<void> initialize(std::uint32_t width, std::uint32_t height);
    Matrix::Result<void> resize(std::uint32_t width, std::uint32_t height);
    void shutdown() noexcept;

    [[nodiscard]] Matrix::RHI::TextureHandle hdrSceneTarget() const noexcept { return sceneHdrRT_; }
    [[nodiscard]] bool isInitialized() const noexcept { return initialized_; }

    Matrix::Result<void> executeComposite(const PostProcessSettings& settings = {});

private:
    Matrix::Result<void> createTargets(std::uint32_t width, std::uint32_t height);
    void destroyTargets() noexcept;

    Matrix::RHI::IRHIDevice& device_;
    bool initialized_ = false;
    std::uint32_t width_ = 1280;
    std::uint32_t height_ = 720;

    Matrix::RHI::TextureHandle sceneHdrRT_{};
    Matrix::RHI::TextureHandle bloomHalf_{};
    Matrix::RHI::TextureHandle bloomQuarter_{};
    Matrix::RHI::TextureHandle bloomEighth_{};
    Matrix::RHI::TextureHandle bloomSixteenth_{};

    Matrix::RHI::ShaderHandle brightDownShader_{};
    Matrix::RHI::ShaderHandle downsampleShader_{};
    Matrix::RHI::ShaderHandle upsampleShader_{};
    Matrix::RHI::ShaderHandle compositeShader_{};

    Matrix::RHI::PipelineHandle brightDownPso_{};
    Matrix::RHI::PipelineHandle downsamplePso_{};
    Matrix::RHI::PipelineHandle upsamplePso_{};
    Matrix::RHI::PipelineHandle compositePso_{};

    Matrix::RHI::BufferHandle postCB_{};
};

} // namespace HorizonCity
