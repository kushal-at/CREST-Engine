#include "matrix/tilemap/tilemap.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace Matrix::Tilemap {

namespace {

std::int32_t floorDiv16(std::int32_t v) noexcept {
    return (v >= 0) ? (v / 16) : ((v - 15) / 16);
}

std::uint32_t mod16(std::int32_t v) noexcept {
    const std::int32_t r = v % 16;
    return static_cast<std::uint32_t>(r < 0 ? (r + 16) : r);
}

} // namespace

TileMap::TileMap(float tileWidth, float tileHeight, MapProjection projection)
    : tileWidth_(std::max(1.0f, tileWidth)),
      tileHeight_(std::max(1.0f, tileHeight)),
      projection_(projection) {}

std::uint64_t TileMap::packChunkKey(std::int32_t cx, std::int32_t cy) noexcept {
    return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(cx)) << 32u) |
           static_cast<std::uint64_t>(static_cast<std::uint32_t>(cy));
}

void TileMap::registerTile(TileDefinition def) {
    definitions_.insert_or_assign(def.id, def);
}

void TileMap::setTileset(std::string texturePath, std::uint32_t cols, std::uint32_t rows) {
    tilesetPath_ = std::move(texturePath);
    tilesetCols_ = std::max(1u, cols);
    tilesetRows_ = std::max(1u, rows);
}

void TileMap::clear() noexcept {
    chunks_.clear();
}

void TileMap::setTile(std::int32_t tx, std::int32_t ty, std::uint16_t tileId) {
    const std::int32_t cx = floorDiv16(tx);
    const std::int32_t cy = floorDiv16(ty);
    const std::uint64_t key = packChunkKey(cx, cy);
    auto& chunk = chunks_[key];
    chunk.chunkX = cx;
    chunk.chunkY = cy;
    const std::uint32_t lx = mod16(tx);
    const std::uint32_t ly = mod16(ty);
    chunk.tiles[ly * TileChunk::kChunkSize + lx] = tileId;
}

std::uint16_t TileMap::getTile(std::int32_t tx, std::int32_t ty) const noexcept {
    const std::int32_t cx = floorDiv16(tx);
    const std::int32_t cy = floorDiv16(ty);
    const auto it = chunks_.find(packChunkKey(cx, cy));
    if (it == chunks_.end()) {
        return 0;
    }
    return it->second.tiles[mod16(ty) * TileChunk::kChunkSize + mod16(tx)];
}

bool TileMap::isSolid(std::int32_t tx, std::int32_t ty) const noexcept {
    const std::uint16_t id = getTile(tx, ty);
    if (id == 0) {
        return false;
    }
    const auto it = definitions_.find(id);
    return it != definitions_.end() && it->second.solid;
}

Vec2 TileMap::tileToWorld(std::int32_t tx, std::int32_t ty) const noexcept {
    const float fx = static_cast<float>(tx);
    const float fy = static_cast<float>(ty);
    switch (projection_) {
    case MapProjection::Orthogonal:
        return {(fx + 0.5f) * tileWidth_, (fy + 0.5f) * tileHeight_};
    case MapProjection::Isometric:
        return {(fx - fy) * (tileWidth_ * 0.5f), (fx + fy) * (tileHeight_ * 0.5f)};
    case MapProjection::Hexagonal: {
        const float xOff = ((ty & 1) != 0) ? (tileWidth_ * 0.5f) : 0.0f;
        return {fx * tileWidth_ + xOff, fy * (tileHeight_ * 0.75f)};
    }
    }
    return {};
}

std::pair<std::int32_t, std::int32_t> TileMap::worldToTile(Vec2 worldPos) const noexcept {
    switch (projection_) {
    case MapProjection::Orthogonal:
        return {static_cast<std::int32_t>(std::floor(worldPos.x / tileWidth_)),
                static_cast<std::int32_t>(std::floor(worldPos.y / tileHeight_))};
    case MapProjection::Isometric: {
        const float hw = tileWidth_ * 0.5f;
        const float hh = tileHeight_ * 0.5f;
        const float gx = (worldPos.x / hw + worldPos.y / hh) * 0.5f;
        const float gy = (worldPos.y / hh - worldPos.x / hw) * 0.5f;
        return {static_cast<std::int32_t>(std::floor(gx)),
                static_cast<std::int32_t>(std::floor(gy))};
    }
    case MapProjection::Hexagonal: {
        const float rowStep = std::max(1e-4f, tileHeight_ * 0.75f);
        const float colStep = std::max(1e-4f, tileWidth_);
        const std::int32_t approxTy = static_cast<std::int32_t>(std::round(worldPos.y / rowStep));
        std::int32_t bestTx = 0;
        std::int32_t bestTy = approxTy;
        float bestDistSq = 1e30f;
        for (std::int32_t cy = approxTy - 1; cy <= approxTy + 1; ++cy) {
            const float xOff = ((cy & 1) != 0) ? (colStep * 0.5f) : 0.0f;
            const std::int32_t approxTx = static_cast<std::int32_t>(std::round((worldPos.x - xOff) / colStep));
            for (std::int32_t cx = approxTx - 1; cx <= approxTx + 1; ++cx) {
                const Vec2 c = tileToWorld(cx, cy);
                const float dx = worldPos.x - c.x;
                const float dy = worldPos.y - c.y;
                const float d2 = dx * dx + dy * dy;
                if (d2 < bestDistSq) {
                    bestDistSq = d2;
                    bestTx = cx;
                    bestTy = cy;
                }
            }
        }
        return {bestTx, bestTy};
    }
    }
    return {0, 0};
}

std::uint8_t TileMap::autoTileMask4(std::int32_t tx, std::int32_t ty, std::uint16_t matchTileId) const noexcept {
    std::uint8_t mask = 0;
    if (getTile(tx, ty - 1) == matchTileId) mask |= 1u;
    if (getTile(tx + 1, ty) == matchTileId) mask |= 2u;
    if (getTile(tx, ty + 1) == matchTileId) mask |= 4u;
    if (getTile(tx - 1, ty) == matchTileId) mask |= 8u;
    return mask;
}

void TileMap::render(Renderer2D& renderer, const Camera2D& camera, Texture2D tilesetTex,
                     std::uint32_t tilesPerRow, double elapsedSeconds, std::int16_t layer,
                     std::uint32_t tilesPerColumn) const {
    const float halfW = (static_cast<float>(camera.viewportWidth) * 0.5f) / std::max(0.05f, camera.zoom);
    const float halfH = (static_cast<float>(camera.viewportHeight) * 0.5f) / std::max(0.05f, camera.zoom);
    const float minX = camera.position.x - halfW - tileWidth_ * 2.0f;
    const float maxX = camera.position.x + halfW + tileWidth_ * 2.0f;
    const float minY = camera.position.y - halfH - tileHeight_ * 2.0f;
    const float maxY = camera.position.y + halfH + tileHeight_ * 2.0f;

    const Texture2D tex = tilesetTex.isValid() ? tilesetTex : renderer.whiteTexture();
    const std::uint32_t cols = std::max(1u, tilesPerRow > 0u ? tilesPerRow : tilesetCols_);
    std::uint32_t rows = (tilesPerColumn > 0u)
                             ? tilesPerColumn
                             : (tilesetRows_ > 1u ? tilesetRows_ : cols);
    if (tilesetTex.isValid() && tilesetTex.width > 0u && tilesetTex.height > 0u &&
        tilesPerColumn == 0u && tilesetRows_ <= 1u && tilesetTex.width != tilesetTex.height) {
        const std::uint32_t cellW = std::max(1u, tilesetTex.width / cols);
        rows = std::max(1u, tilesetTex.height / cellW);
    }

    for (const auto& [key, chunk] : chunks_) {
        (void)key;
        const std::int32_t baseX = chunk.chunkX * static_cast<std::int32_t>(TileChunk::kChunkSize);
        const std::int32_t baseY = chunk.chunkY * static_cast<std::int32_t>(TileChunk::kChunkSize);

        for (std::uint32_t ly = 0; ly < TileChunk::kChunkSize; ++ly) {
            for (std::uint32_t lx = 0; lx < TileChunk::kChunkSize; ++lx) {
                const std::uint16_t tid = chunk.tiles[ly * TileChunk::kChunkSize + lx];
                if (tid == 0) {
                    continue;
                }
                const Vec2 worldPos = tileToWorld(baseX + static_cast<std::int32_t>(lx),
                                                  baseY + static_cast<std::int32_t>(ly));
                if (worldPos.x < minX || worldPos.x > maxX || worldPos.y < minY || worldPos.y > maxY) {
                    continue;
                }

                std::uint32_t visualId = static_cast<std::uint32_t>(tid - 1u);
                Color tint = Color::white();
                if (const auto it = definitions_.find(tid); it != definitions_.end()) {
                    tint = it->second.tint;
                    if (it->second.animated && it->second.frameCount > 1) {
                        const auto animOffset = static_cast<std::uint32_t>(
                            std::max(0.0, elapsedSeconds) * it->second.animFps) % it->second.frameCount;
                        visualId += animOffset;
                    }
                }

                SpriteDesc s;
                s.texture = tex;
                s.position = worldPos;
                s.size = {tileWidth_, tileHeight_};
                s.color = tint;
                s.layer = layer;
                if (tilesetTex.isValid() && (cols > 1u || rows > 1u)) {
                    const float invU = 1.0f / static_cast<float>(cols);
                    const float invV = 1.0f / static_cast<float>(rows);
                    s.uv = {static_cast<float>(visualId % cols) * invU,
                            static_cast<float>(visualId / cols) * invV,
                            invU, invV};
                }
                renderer.drawSprite(s);
            }
        }
    }
}

std::string TileMap::serializeToText() const {
    std::ostringstream os;
    os << "matrix_tiles_version=1\n";
    os << "tile_size=" << tileWidth_ << "," << tileHeight_ << "\n";
    os << "projection=" << static_cast<int>(projection_) << "\n";
    if (!tilesetPath_.empty()) {
        os << "tileset=" << tilesetPath_ << "\n";
    }
    if (tilesetCols_ > 1u || tilesetRows_ > 1u) {
        os << "tileset_grid=" << tilesetCols_ << "," << tilesetRows_ << "\n";
    }
    std::vector<std::uint16_t> defIds;
    defIds.reserve(definitions_.size());
    for (const auto& [id, _] : definitions_) {
        defIds.push_back(id);
    }
    std::sort(defIds.begin(), defIds.end());
    for (const auto id : defIds) {
        const auto& d = definitions_.at(id);
        os << "def " << d.id << " " << (d.solid ? 1 : 0) << " " << (d.animated ? 1 : 0) << " "
           << d.frameCount << " " << d.animFps << " " << d.tint.r << " " << d.tint.g << " "
           << d.tint.b << " " << d.tint.a << "\n";
    }
    for (const auto& [key, chunk] : chunks_) {
        (void)key;
        for (std::uint32_t ly = 0; ly < TileChunk::kChunkSize; ++ly) {
            for (std::uint32_t lx = 0; lx < TileChunk::kChunkSize; ++lx) {
                const std::uint16_t tid = chunk.tiles[ly * TileChunk::kChunkSize + lx];
                if (tid != 0) {
                    os << "t " << (chunk.chunkX * 16 + static_cast<std::int32_t>(lx)) << " "
                       << (chunk.chunkY * 16 + static_cast<std::int32_t>(ly)) << " " << tid << "\n";
                }
            }
        }
    }
    return os.str();
}

Result<void> TileMap::deserializeFromText(const std::string& text) {
    std::istringstream is(text);
    std::string line;
    bool sawVersion = false;
    chunks_.clear();
    tilesetPath_.clear();
    tilesetCols_ = 1;
    tilesetRows_ = 1;

    while (std::getline(is, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.rfind("matrix_tiles_version=1", 0) == 0) {
            sawVersion = true;
        } else if (line.rfind("tile_size=", 0) == 0) {
            std::string rest = line.substr(10);
            const auto comma = rest.find(',');
            if (comma != std::string::npos) {
                rest[comma] = ' ';
                std::istringstream ls(rest);
                float tw = tileWidth_;
                float th = tileHeight_;
                if ((ls >> tw >> th) && tw > 0.0f && th > 0.0f) {
                    tileWidth_ = tw;
                    tileHeight_ = th;
                }
            }
        } else if (line.rfind("projection=", 0) == 0) {
            std::istringstream ls(line.substr(11));
            int projInt = 0;
            if ((ls >> projInt) && projInt >= 0 && projInt <= 2) {
                projection_ = static_cast<MapProjection>(projInt);
            }
        } else if (line.rfind("tileset=", 0) == 0) {
            std::string p = line.substr(8);
            if (p.size() >= 2 && p.front() == '"' && p.back() == '"') {
                p = p.substr(1, p.size() - 2);
            }
            tilesetPath_ = std::move(p);
        } else if (line.rfind("tileset_grid=", 0) == 0) {
            std::string rest = line.substr(13);
            const auto comma = rest.find(',');
            if (comma != std::string::npos) {
                rest[comma] = ' ';
                std::istringstream ls(rest);
                std::uint32_t c = 1, r = 1;
                if ((ls >> c >> r) && c >= 1u && r >= 1u) {
                    tilesetCols_ = c;
                    tilesetRows_ = r;
                }
            }
        } else if (line.rfind("def ", 0) == 0) {
            std::istringstream ls(line.substr(4));
            TileDefinition def;
            int solid = 0, anim = 0;
            if (ls >> def.id >> solid >> anim >> def.frameCount >> def.animFps >>
                def.tint.r >> def.tint.g >> def.tint.b >> def.tint.a) {
                def.solid = (solid != 0);
                def.animated = (anim != 0);
                def.frameCount = std::max(1u, def.frameCount);
                registerTile(def);
            }
        } else if (line.rfind("t ", 0) == 0) {
            std::istringstream ls(line.substr(2));
            std::int32_t tx = 0, ty = 0;
            std::uint16_t tid = 0;
            if (ls >> tx >> ty >> tid) {
                setTile(tx, ty, tid);
            }
        }
    }
    return sawVersion ? Result<void>::ok()
                      : Result<void>::err(ErrorCode::IoFailure, "Missing matrix_tiles_version");
}

} // namespace Matrix::Tilemap
