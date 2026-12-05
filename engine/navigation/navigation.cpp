#include "matrix/navigation/navigation.hpp"

#include <algorithm>
#include <cmath>
#include <queue>

namespace Matrix::Navigation {

namespace {

bool rectsOverlap(RectF a, RectF b) noexcept {
    return !(a.x + a.width < b.x || b.x + b.width < a.x ||
             a.y + a.height < b.y || b.y + b.height < a.y);
}

} // namespace

std::uint64_t DeterministicRng::nextU64() noexcept {
    std::uint64_t x = state_;
    x ^= x >> 12u;
    x ^= x << 25u;
    x ^= x >> 27u;
    state_ = x;
    return x * 0x2545F4914F6CDD1DULL;
}

float DeterministicRng::nextFloat01() noexcept {
    return static_cast<float>(nextU64() >> 40u) / 16777216.0f;
}

std::int32_t DeterministicRng::rangeInt(std::int32_t minInclusive,
                                        std::int32_t maxInclusive) noexcept {
    if (maxInclusive <= minInclusive) {
        return minInclusive;
    }
    const std::uint64_t span =
        static_cast<std::uint64_t>(static_cast<std::int64_t>(maxInclusive) -
                                   static_cast<std::int64_t>(minInclusive)) +
        1ULL;
    return minInclusive + static_cast<std::int32_t>(nextU64() % span);
}

NavGrid::NavGrid(std::uint32_t width, std::uint32_t height, float cellSize)
    : width_(std::max(1u, width)),
      height_(std::max(1u, height)),
      cellSize_(std::max(1.0f, cellSize)),
      blocked_(static_cast<std::size_t>(width_) * height_, 0u) {}

bool NavGrid::inBounds(std::int32_t x, std::int32_t y) const noexcept {
    return x >= 0 && y >= 0 &&
           static_cast<std::uint32_t>(x) < width_ &&
           static_cast<std::uint32_t>(y) < height_;
}

void NavGrid::setBlocked(std::int32_t x, std::int32_t y, bool blocked) {
    if (inBounds(x, y)) {
        blocked_[static_cast<std::size_t>(y) * width_ + static_cast<std::size_t>(x)] =
            blocked ? 1u : 0u;
    }
}

bool NavGrid::isBlocked(std::int32_t x, std::int32_t y) const noexcept {
    if (!inBounds(x, y)) {
        return true;
    }
    return blocked_[static_cast<std::size_t>(y) * width_ + static_cast<std::size_t>(x)] != 0u;
}

Vec2 NavGrid::gridToWorld(GridCoord c) const noexcept {
    return {(static_cast<float>(c.x) + 0.5f) * cellSize_,
            (static_cast<float>(c.y) + 0.5f) * cellSize_};
}

GridCoord NavGrid::worldToGrid(Vec2 p) const noexcept {
    return {static_cast<std::int32_t>(std::floor(p.x / cellSize_)),
            static_cast<std::int32_t>(std::floor(p.y / cellSize_))};
}

std::vector<GridCoord> NavGrid::findPath(GridCoord start, GridCoord goal, bool allowDiagonal) const {
    if (isBlocked(start.x, start.y) || isBlocked(goal.x, goal.y)) {
        return {};
    }
    if (start == goal) {
        return {start};
    }

    const std::size_t total = static_cast<std::size_t>(width_) * height_;
    auto indexOf = [&](std::int32_t x, std::int32_t y) -> std::size_t {
        return static_cast<std::size_t>(y) * width_ + static_cast<std::size_t>(x);
    };

    std::vector<float> gScore(total, 1e30f);
    std::vector<std::int32_t> cameFrom(total, -1);
    std::vector<std::uint8_t> closed(total, 0u);

    struct OpenNode {
        float f;
        std::size_t idx;
        bool operator>(const OpenNode& o) const noexcept { return f > o.f; }
    };
    std::priority_queue<OpenNode, std::vector<OpenNode>, std::greater<OpenNode>> open;

    auto heuristic = [&](std::int32_t x, std::int32_t y) -> float {
        const float dx = static_cast<float>(std::abs(goal.x - x));
        const float dy = static_cast<float>(std::abs(goal.y - y));
        return std::sqrt(dx * dx + dy * dy);
    };

    const std::size_t startIdx = indexOf(start.x, start.y);
    const std::size_t goalIdx = indexOf(goal.x, goal.y);
    gScore[startIdx] = 0.0f;
    open.push({heuristic(start.x, start.y), startIdx});

    constexpr std::int32_t dx8[8] = {1, -1, 0, 0, 1, 1, -1, -1};
    constexpr std::int32_t dy8[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    const int dirCount = allowDiagonal ? 8 : 4;

    while (!open.empty()) {
        const auto cur = open.top();
        open.pop();
        if (closed[cur.idx]) {
            continue;
        }
        closed[cur.idx] = 1u;
        if (cur.idx == goalIdx) {
            std::vector<GridCoord> path;
            std::int32_t walk = static_cast<std::int32_t>(goalIdx);
            while (walk >= 0) {
                const auto ux = static_cast<std::int32_t>(static_cast<std::size_t>(walk) % width_);
                const auto uy = static_cast<std::int32_t>(static_cast<std::size_t>(walk) / width_);
                path.push_back({ux, uy});
                walk = cameFrom[static_cast<std::size_t>(walk)];
            }
            std::reverse(path.begin(), path.end());
            return path;
        }

        const std::int32_t cx = static_cast<std::int32_t>(cur.idx % width_);
        const std::int32_t cy = static_cast<std::int32_t>(cur.idx / width_);

        for (int d = 0; d < dirCount; ++d) {
            const std::int32_t nx = cx + dx8[d];
            const std::int32_t ny = cy + dy8[d];
            if (isBlocked(nx, ny)) {
                continue;
            }
            if (d >= 4 && (isBlocked(cx + dx8[d], cy) || isBlocked(cx, cy + dy8[d]))) {
                continue;
            }
            const std::size_t nIdx = indexOf(nx, ny);
            if (closed[nIdx]) {
                continue;
            }
            const float stepCost = (d < 4) ? 1.0f : 1.4142135f;
            const float tentative = gScore[cur.idx] + stepCost;
            if (tentative < gScore[nIdx]) {
                cameFrom[nIdx] = static_cast<std::int32_t>(cur.idx);
                gScore[nIdx] = tentative;
                open.push({tentative + heuristic(nx, ny), nIdx});
            }
        }
    }
    return {};
}

std::vector<Vec2> NavGrid::findWorldPath(Vec2 startWorld, Vec2 goalWorld, bool smooth) const {
    const auto gridPath = findPath(worldToGrid(startWorld), worldToGrid(goalWorld), true);
    std::vector<Vec2> worldPath;
    worldPath.reserve(gridPath.size());
    for (const auto& c : gridPath) {
        worldPath.push_back(gridToWorld(c));
    }
    if (!smooth || worldPath.size() <= 2) {
        return worldPath;
    }

    // Collinear waypoint pruning
    std::vector<Vec2> pruned;
    pruned.push_back(worldPath.front());
    for (std::size_t i = 1; i + 1 < worldPath.size(); ++i) {
        const Vec2 d1 = worldPath[i] - pruned.back();
        const Vec2 d2 = worldPath[i + 1] - worldPath[i];
        const float cross = std::abs(d1.x * d2.y - d1.y * d2.x);
        if (cross > 1e-3f) {
            pruned.push_back(worldPath[i]);
        }
    }
    pruned.push_back(worldPath.back());
    return pruned;
}

Quadtree2D::Quadtree2D(RectF bounds, std::uint32_t maxDepth, std::uint32_t maxItemsPerNode)
    : maxDepth_(maxDepth), maxItemsPerNode_(std::max(1u, maxItemsPerNode)) {
    nodes_.push_back(Node{bounds, {}, {-1, -1, -1, -1}, 0});
}

void Quadtree2D::clear() {
    const RectF rootBounds = nodes_.front().bounds;
    nodes_.clear();
    nodes_.push_back(Node{rootBounds, {}, {-1, -1, -1, -1}, 0});
}

void Quadtree2D::subdivide(std::size_t nodeIdx) {
    const RectF b = nodes_[nodeIdx].bounds;
    const float hw = b.width * 0.5f;
    const float hh = b.height * 0.5f;
    const std::uint32_t nextDepth = nodes_[nodeIdx].depth + 1u;

    const RectF sub[4] = {
        {b.x, b.y, hw, hh},
        {b.x + hw, b.y, hw, hh},
        {b.x, b.y + hh, hw, hh},
        {b.x + hw, b.y + hh, hw, hh},
    };
    for (int i = 0; i < 4; ++i) {
        const std::int32_t childIdx = static_cast<std::int32_t>(nodes_.size());
        nodes_[nodeIdx].children[i] = childIdx;
        nodes_.push_back(Node{sub[i], {}, {-1, -1, -1, -1}, nextDepth});
    }
}

void Quadtree2D::insert(const SpatialItem& item) {
    insertInto(0, item);
}

void Quadtree2D::insertInto(std::size_t nodeIdx, const SpatialItem& item) {
    if (!rectsOverlap(nodes_[nodeIdx].bounds, item.bounds)) {
        return;
    }
    if (nodes_[nodeIdx].children[0] == -1) {
        nodes_[nodeIdx].items.push_back(item);
        if (nodes_[nodeIdx].items.size() > maxItemsPerNode_ &&
            nodes_[nodeIdx].depth < maxDepth_) {
            subdivide(nodeIdx);
            auto moved = std::move(nodes_[nodeIdx].items);
            nodes_[nodeIdx].items.clear();
            for (const auto& m : moved) {
                for (int c = 0; c < 4; ++c) {
                    insertInto(static_cast<std::size_t>(nodes_[nodeIdx].children[c]), m);
                }
            }
        }
        return;
    }
    for (int c = 0; c < 4; ++c) {
        insertInto(static_cast<std::size_t>(nodes_[nodeIdx].children[c]), item);
    }
}

std::vector<std::uint64_t> Quadtree2D::query(RectF area) const {
    std::vector<std::uint64_t> out;
    queryNode(0, area, out);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

void Quadtree2D::queryNode(std::size_t nodeIdx, RectF area, std::vector<std::uint64_t>& out) const {
    const auto& n = nodes_[nodeIdx];
    if (!rectsOverlap(n.bounds, area)) {
        return;
    }
    for (const auto& it : n.items) {
        if (rectsOverlap(it.bounds, area)) {
            out.push_back(it.id);
        }
    }
    if (n.children[0] != -1) {
        for (int c = 0; c < 4; ++c) {
            queryNode(static_cast<std::size_t>(n.children[c]), area, out);
        }
    }
}

namespace Steering {

Vec2 seek(Vec2 pos, Vec2 vel, Vec2 target, float maxSpeed) noexcept {
    const Vec2 to = target - pos;
    const float d = std::sqrt(to.x * to.x + to.y * to.y);
    if (d < 1e-5f) {
        return {0.0f, 0.0f};
    }
    const Vec2 desired = (to / d) * maxSpeed;
    return desired - vel;
}

Vec2 arrive(Vec2 pos, Vec2 vel, Vec2 target, float maxSpeed, float slowRadius) noexcept {
    const Vec2 to = target - pos;
    const float d = std::sqrt(to.x * to.x + to.y * to.y);
    if (d < 1e-5f) {
        return {-vel.x, -vel.y};
    }
    const float speed = (d < slowRadius && slowRadius > 1e-3f) ? (maxSpeed * (d / slowRadius)) : maxSpeed;
    const Vec2 desired = (to / d) * speed;
    return desired - vel;
}

} // namespace Steering

} // namespace Matrix::Navigation
