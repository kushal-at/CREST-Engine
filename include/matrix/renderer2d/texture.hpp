#pragma once

#include "matrix/core/result.hpp"
#include "matrix/renderer/rhi_device.hpp"
#include "matrix/renderer2d/math2d.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace Matrix {

struct ImageData {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> rgbaPixels;
};

/// Defensive image loader supporting PNG, 24/32-bit BMP, and uncompressed/RLE TGA files.
/// Resolves paths via `AssetVFS` (mounted `.matrixpack` archives first, then filesystem).
class ImageLoader {
public:
    static constexpr std::uint32_t kMaxImageDimension = 8192;

    [[nodiscard]] static Result<ImageData> loadFromMemory(const std::uint8_t* bytes,
                                                          std::size_t sizeBytes);
    [[nodiscard]] static Result<ImageData> loadFromFile(const std::string& path);
    [[nodiscard]] static Result<std::vector<std::uint8_t>> encodePng(const ImageData& image);
};

struct Texture2D {
    RHI::TextureHandle handle{};
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    RHI::FilterMode filter = RHI::FilterMode::Nearest;

    [[nodiscard]] bool isValid() const noexcept { return handle.isValid(); }
};

struct SubTexture {
    Texture2D texture{};
    RectF uv{0.0f, 0.0f, 1.0f, 1.0f};
    std::uint32_t pixelWidth = 0;
    std::uint32_t pixelHeight = 0;
};

/// Maps named or grid-indexed sub-regions inside a single Texture2D atlas.
class TextureAtlas {
public:
    explicit TextureAtlas(Texture2D texture = {}) noexcept : texture_(texture) {}

    void setTexture(Texture2D texture) noexcept { texture_ = texture; }
    [[nodiscard]] const Texture2D& texture() const noexcept { return texture_; }

    void addRegion(std::string name,
                   std::uint32_t pixelX,
                   std::uint32_t pixelY,
                   std::uint32_t pixelW,
                   std::uint32_t pixelH);

    [[nodiscard]] SubTexture getRegion(const std::string& name) const;
    [[nodiscard]] SubTexture gridCell(std::uint32_t col,
                                      std::uint32_t row,
                                      std::uint32_t cellWidth,
                                      std::uint32_t cellHeight) const noexcept;

private:
    Texture2D texture_{};
    std::unordered_map<std::string, SubTexture> regions_;
};

} // namespace Matrix
