#pragma once

#include "matrix/core/result.hpp"
#include "matrix/renderer2d/camera2d.hpp"
#include "matrix/renderer2d/renderer2d.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace Matrix::Tilemap {

enum class MapProjection : std::uint8_t {
    Orthogonal = 0,
    Isometric = 1,
    Hexagonal = 2
};

struct TileDefinition {
    std::uint16_t id = 0;
    bool solid = false;
    bool animated = false;
    std::uint32_t frameCount = 1;
    float animFps = 6.0f;
    Color tint = Color::white();
};

struct TileChunk {
    static constexpr std::uint32_t kChunkSize = 16;

    std::int32_t chunkX = 0;
    std::int32_t chunkY = 0;
    std::array<std::uint16_t, kChunkSize * kChunkSize> tiles{};
};

/// Chunked, frustum-culled multi-projection 2D tilemap supporting orthogonal,
/// isometric, and hexagonal layouts, auto-tiling, collisions, and `.matrixtiles` I/O.
class TileMap {
public:
    TileMap(float tileWidth = 32.0f,
            float tileHeight = 32.0f,
            MapProjection projection = MapProjection::Orthogonal);

    void registerTile(TileDefinition def);
    void setTileset(std::string texturePath, std::uint32_t cols, std::uint32_t rows);
    void clear() noexcept;
    void setTile(std::int32_t tx, std::int32_t ty, std::uint16_t tileId);
    [[nodiscard]] std::uint16_t getTile(std::int32_t tx, std::int32_t ty) const noexcept;
    [[nodiscard]] bool isSolid(std::int32_t tx, std::int32_t ty) const noexcept;

    [[nodiscard]] Vec2 tileToWorld(std::int32_t tx, std::int32_t ty) const noexcept;
    [[nodiscard]] std::pair<std::int32_t, std::int32_t> worldToTile(Vec2 worldPos) const noexcept;

    /// Computes 4-neighbor NESW auto-tile bitmask (N=1, E=2, S=4, W=8).
    [[nodiscard]] std::uint8_t autoTileMask4(std::int32_t tx, std::int32_t ty,
                                             std::uint16_t matchTileId) const noexcept;

    void render(Renderer2D& renderer, const Camera2D& camera, Texture2D tilesetTex,
                std::uint32_t tilesPerRow = 0, double elapsedSeconds = 0.0,
                std::int16_t layer = -1, std::uint32_t tilesPerColumn = 0) const;

    [[nodiscard]] std::size_t chunkCount() const noexcept { return chunks_.size(); }
    [[nodiscard]] float tileWidth() const noexcept { return tileWidth_; }
    [[nodiscard]] float tileHeight() const noexcept { return tileHeight_; }
    [[nodiscard]] MapProjection projection() const noexcept { return projection_; }
    [[nodiscard]] const std::string& tilesetPath() const noexcept { return tilesetPath_; }
    [[nodiscard]] std::uint32_t tilesetCols() const noexcept { return tilesetCols_; }
    [[nodiscard]] std::uint32_t tilesetRows() const noexcept { return tilesetRows_; }

    [[nodiscard]] std::string serializeToText() const;
    Result<void> deserializeFromText(const std::string& text);

private:
    static std::uint64_t packChunkKey(std::int32_t cx, std::int32_t cy) noexcept;

    float tileWidth_ = 32.0f;
    float tileHeight_ = 32.0f;
    MapProjection projection_ = MapProjection::Orthogonal;
    std::string tilesetPath_;
    std::uint32_t tilesetCols_ = 1;
    std::uint32_t tilesetRows_ = 1;
    std::unordered_map<std::uint16_t, TileDefinition> definitions_;
    std::unordered_map<std::uint64_t, TileChunk> chunks_;
};

} // namespace Matrix::Tilemap
