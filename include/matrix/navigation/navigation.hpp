#pragma once

#include "matrix/renderer2d/math2d.hpp"

#include <cstdint>
#include <vector>

namespace Matrix::Navigation {

class DeterministicRng {
public:
    explicit DeterministicRng(std::uint64_t seed = 0x9e3779b97f4a7c15ULL) noexcept
        : state_(seed == 0 ? 1ULL : seed) {}

    [[nodiscard]] std::uint64_t nextU64() noexcept;
    [[nodiscard]] float nextFloat01() noexcept;
    [[nodiscard]] std::int32_t rangeInt(std::int32_t minInclusive, std::int32_t maxInclusive) noexcept;

private:
    std::uint64_t state_;
};

struct GridCoord {
    std::int32_t x = 0;
    std::int32_t y = 0;
    bool operator==(GridCoord o) const noexcept { return x == o.x && y == o.y; }
};

/// 2D A* grid pathfinder with dynamic obstacles and line-of-sight path smoothing.
class NavGrid {
public:
    NavGrid(std::uint32_t width, std::uint32_t height, float cellSize = 32.0f);

    void setBlocked(std::int32_t x, std::int32_t y, bool blocked);
    [[nodiscard]] bool isBlocked(std::int32_t x, std::int32_t y) const noexcept;
    [[nodiscard]] bool inBounds(std::int32_t x, std::int32_t y) const noexcept;

    [[nodiscard]] std::vector<GridCoord> findPath(GridCoord start, GridCoord goal,
                                                  bool allowDiagonal = true) const;
    [[nodiscard]] std::vector<Vec2> findWorldPath(Vec2 startWorld, Vec2 goalWorld,
                                                  bool smooth = true) const;

    [[nodiscard]] Vec2 gridToWorld(GridCoord c) const noexcept;
    [[nodiscard]] GridCoord worldToGrid(Vec2 p) const noexcept;

private:
    std::uint32_t width_ = 1;
    std::uint32_t height_ = 1;
    float cellSize_ = 32.0f;
    std::vector<std::uint8_t> blocked_;
};

struct SpatialItem {
    std::uint64_t id = 0;
    RectF bounds{};
};

/// Quadtree spatial partitioning for broad-phase 2D queries.
class Quadtree2D {
public:
    explicit Quadtree2D(RectF bounds, std::uint32_t maxDepth = 6, std::uint32_t maxItemsPerNode = 8);

    void clear();
    void insert(const SpatialItem& item);
    [[nodiscard]] std::vector<std::uint64_t> query(RectF area) const;

private:
    struct Node {
        RectF bounds{};
        std::vector<SpatialItem> items;
        std::int32_t children[4]{-1, -1, -1, -1};
        std::uint32_t depth = 0;
    };

    void insertInto(std::size_t nodeIdx, const SpatialItem& item);
    void queryNode(std::size_t nodeIdx, RectF area, std::vector<std::uint64_t>& out) const;
    void subdivide(std::size_t nodeIdx);

    std::uint32_t maxDepth_;
    std::uint32_t maxItemsPerNode_;
    std::vector<Node> nodes_;
};

namespace Steering {
[[nodiscard]] Vec2 seek(Vec2 pos, Vec2 vel, Vec2 target, float maxSpeed) noexcept;
[[nodiscard]] Vec2 arrive(Vec2 pos, Vec2 vel, Vec2 target, float maxSpeed, float slowRadius) noexcept;
} // namespace Steering

} // namespace Matrix::Navigation
