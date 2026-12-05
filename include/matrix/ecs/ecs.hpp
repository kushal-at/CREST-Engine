#pragma once

#include "matrix/core/assert.hpp"
#include "matrix/jobs/job_system.hpp"
#include "matrix/memory/memory.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <tuple>
#include <typeindex>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Matrix::ECS {

struct EntityId {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    [[nodiscard]] constexpr bool isNull() const noexcept { return generation == 0; }
    [[nodiscard]] constexpr bool operator==(EntityId other) const noexcept {
        return index == other.index && generation == other.generation;
    }
    [[nodiscard]] constexpr bool operator!=(EntityId other) const noexcept {
        return !(*this == other);
    }
    static constexpr EntityId null() noexcept { return {0u, 0u}; }
};

using ComponentId = std::uint16_t;
inline constexpr std::size_t kMaxComponents = 128;
inline constexpr std::uint32_t kChunkCapacity = 256;

struct Signature {
    std::uint64_t words[2]{0, 0};

    void set(ComponentId id) noexcept {
        words[id >> 6u] |= (1ULL << (id & 63u));
    }
    void clear(ComponentId id) noexcept {
        words[id >> 6u] &= ~(1ULL << (id & 63u));
    }
    [[nodiscard]] bool has(ComponentId id) const noexcept {
        return (words[id >> 6u] & (1ULL << (id & 63u))) != 0ULL;
    }
    [[nodiscard]] bool containsAll(const Signature& required) const noexcept {
        return ((words[0] & required.words[0]) == required.words[0]) &&
               ((words[1] & required.words[1]) == required.words[1]);
    }
    [[nodiscard]] bool intersects(const Signature& other) const noexcept {
        return ((words[0] & other.words[0]) != 0ULL) ||
               ((words[1] & other.words[1]) != 0ULL);
    }
    [[nodiscard]] bool operator==(const Signature& other) const noexcept {
        return words[0] == other.words[0] && words[1] == other.words[1];
    }
};

struct SignatureHash {
    std::size_t operator()(const Signature& s) const noexcept {
        return static_cast<std::size_t>(s.words[0] ^ (s.words[1] * 0x9e3779b97f4a7c15ULL));
    }
};

struct FieldMeta {
    std::string_view name;
    std::size_t offset = 0;
    std::size_t size = 0;
};

struct ComponentTypeInfo {
    ComponentId id = 0;
    std::size_t size = 0;
    std::size_t alignment = 1;
    std::string name;
    std::vector<FieldMeta> fields;
    void (*defaultConstruct)(void* dst) = nullptr;
    void (*moveConstruct)(void* dst, void* src) = nullptr;
    void (*moveAssign)(void* dst, void* src) = nullptr;
    void (*destruct)(void* dst) = nullptr;
};

class ComponentRegistry {
public:
    static ComponentRegistry& instance() noexcept;

    template <typename T>
    static ComponentId idOf() {
        static const ComponentId id = registerType<T>(typeid(T).name());
        return id;
    }

    template <typename T>
    static ComponentId registerType(std::string name, std::vector<FieldMeta> fields = {}) {
        auto& reg = instance();
        std::lock_guard<std::mutex> lock(reg.mutex_);
        const std::type_index key(typeid(T));
        if (auto it = reg.typeToId_.find(key); it != reg.typeToId_.end()) {
            return it->second;
        }
        MATRIX_VERIFY(reg.typeCount_ < kMaxComponents,
                      "Matrix::ECS exceeded kMaxComponents (128)");
        ComponentTypeInfo info;
        info.id = static_cast<ComponentId>(reg.typeCount_);
        info.size = std::max<std::size_t>(1, sizeof(T));
        info.alignment = alignof(T);
        info.name = std::move(name);
        info.fields = std::move(fields);
        info.defaultConstruct = [](void* dst) {
            if constexpr (std::is_default_constructible_v<T>) {
                new (dst) T();
            }
        };
        info.moveConstruct = [](void* dst, void* src) {
            new (dst) T(std::move(*static_cast<T*>(src)));
        };
        info.moveAssign = [](void* dst, void* src) {
            *static_cast<T*>(dst) = std::move(*static_cast<T*>(src));
        };
        info.destruct = [](void* dst) { static_cast<T*>(dst)->~T(); };
        const ComponentId assignedId = info.id;
        reg.typeToId_[key] = assignedId;
        reg.types_[assignedId] = std::move(info);
        ++reg.typeCount_;
        return assignedId;
    }

    [[nodiscard]] const ComponentTypeInfo& get(ComponentId id) const {
        std::lock_guard<std::mutex> lock(mutex_);
        MATRIX_VERIFY(static_cast<std::size_t>(id) < typeCount_ &&
                          static_cast<std::size_t>(id) < kMaxComponents,
                      "ComponentRegistry::get ComponentId out of range");
        return types_[id];
    }
    [[nodiscard]] std::size_t count() const noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        return typeCount_;
    }

private:
    mutable std::mutex mutex_;
    std::array<ComponentTypeInfo, kMaxComponents> types_{};
    std::size_t typeCount_ = 0;
    std::unordered_map<std::type_index, ComponentId> typeToId_;
};

/// Contiguous Structure-of-Arrays (SoA) chunk storing up to 256 entities of one archetype.
struct ArchetypeChunk {
    std::array<EntityId, kChunkCapacity> entities{};
    std::vector<std::uint8_t*> columnPtrs;
    std::vector<std::uint64_t> columnChangeTicks;
    std::uint8_t* rawStorage = nullptr;
    std::size_t storageBytes = 0;
    std::size_t storageAlignment = 64;
    std::uint32_t chunkIndex = 0;
    std::uint32_t count = 0;

    ArchetypeChunk() = default;
    ~ArchetypeChunk();

    ArchetypeChunk(const ArchetypeChunk&) = delete;
    ArchetypeChunk& operator=(const ArchetypeChunk&) = delete;
    ArchetypeChunk(ArchetypeChunk&& other) noexcept;
    ArchetypeChunk& operator=(ArchetypeChunk&& other) noexcept;
};

struct Archetype {
    Signature signature;
    std::vector<ComponentId> componentIds;
    std::vector<std::size_t> columnOffsets;
    std::size_t chunkStorageBytes = 0;
    std::size_t chunkAlignment = 64;
    std::size_t firstFreeChunkHint = 0;
    std::vector<std::unique_ptr<ArchetypeChunk>> chunks;
    std::array<std::int16_t, kMaxComponents> idToColumn{};

    Archetype();

    [[nodiscard]] std::int16_t columnIndex(ComponentId id) const noexcept {
        return id < kMaxComponents ? idToColumn[id] : -1;
    }
};

template <typename... Ts>
struct Without {};

class World;

/// Deferred structural command buffer safe to record during iteration.
class CommandBuffer {
public:
    void destroyEntity(EntityId entity);

    template <typename T>
    void addComponent(EntityId entity, T value);

    template <typename T>
    void removeComponent(EntityId entity);

    void flush(World& world) {
        for (auto& op : ops_) {
            op(world);
        }
        ops_.clear();
    }

    void clear() noexcept { ops_.clear(); }
    [[nodiscard]] std::size_t size() const noexcept { return ops_.size(); }

private:
    std::vector<std::function<void(World&)>> ops_;
};

/// Archetype-based, SoA-chunked Entity Component System.
class World {
public:
    World();
    ~World();

    World(const World&) = delete;
    World& operator=(const World&) = delete;

    [[nodiscard]] EntityId createEntity();
    void destroyEntity(EntityId entity);
    [[nodiscard]] bool isAlive(EntityId entity) const noexcept;

    [[nodiscard]] std::size_t aliveCount() const noexcept { return aliveCount_; }
    [[nodiscard]] std::size_t archetypeCount() const noexcept { return archetypes_.size(); }
    [[nodiscard]] std::uint64_t changeTick() const noexcept { return currentTick_; }
    void advanceTick() noexcept { ++currentTick_; }

    template <typename T, typename... Args>
    T* tryAdd(EntityId entity, Args&&... args) {
        if (!isAlive(entity)) {
            return nullptr;
        }
        const ComponentId cid = ComponentRegistry::idOf<T>();
        auto& loc = entities_[entity.index];
        if (loc.archetype->signature.has(cid)) {
            const std::int16_t col = loc.archetype->columnIndex(cid);
            auto* ptr = reinterpret_cast<T*>(loc.chunk->columnPtrs[static_cast<std::size_t>(col)]) + loc.row;
            *ptr = T(std::forward<Args>(args)...);
            loc.chunk->columnChangeTicks[static_cast<std::size_t>(col)] = currentTick_;
            return ptr;
        }

        Signature nextSig = loc.archetype->signature;
        nextSig.set(cid);
        Archetype* dstArch = getOrCreateArchetype(nextSig);
        auto [dstChunk, dstRow] = allocateRow(dstArch, entity);

        // Construct new component BEFORE moving existing columns so an exception cleanly rolls back dstRow
        const std::int16_t dstCol = dstArch->columnIndex(cid);
        T* created = reinterpret_cast<T*>(dstChunk->columnPtrs[static_cast<std::size_t>(dstCol)]) + dstRow;
        try {
            new (created) T(std::forward<Args>(args)...);
        } catch (...) {
            freeRow(dstArch, dstChunk, dstRow, false);
            throw;
        }
        dstChunk->columnChangeTicks[static_cast<std::size_t>(dstCol)] = currentTick_;

        // Move existing components
        moveSharedColumns(loc.archetype, loc.chunk, loc.row, dstArch, dstChunk, dstRow);

        // Free old row via swap-and-pop (destructing moved-from columns)
        freeRow(loc.archetype, loc.chunk, loc.row, true);

        loc.archetype = dstArch;
        loc.chunk = dstChunk;
        loc.row = dstRow;
        return created;
    }

    template <typename T, typename... Args>
    T& add(EntityId entity, Args&&... args) {
        T* ptr = tryAdd<T>(entity, std::forward<Args>(args)...);
        MATRIX_VERIFY(ptr != nullptr, "World::add<T> called on dead or invalid EntityId");
        return *ptr;
    }

    /// Spawns `count` entities directly in the `[Ts...]` archetype with zero intermediate migrations.
    template <typename... Ts, typename Fn>
    void spawnBatch(std::size_t count, Fn&& initFn) {
        if (count == 0) {
            return;
        }
        Signature sig{};
        (sig.set(ComponentRegistry::idOf<Ts>()), ...);
        Archetype* arch = getOrCreateArchetype(sig);
        const std::array<ComponentId, sizeof...(Ts)> ids{ComponentRegistry::idOf<Ts>()...};
        std::array<std::int16_t, sizeof...(Ts)> cols{};
        for (std::size_t i = 0; i < sizeof...(Ts); ++i) {
            cols[i] = arch->columnIndex(ids[i]);
        }
        entities_.reserve(entities_.size() + count);
        for (std::size_t i = 0; i < count; ++i) {
            std::uint32_t index = 0;
            if (!freeSlots_.empty()) {
                index = freeSlots_.back();
                freeSlots_.pop_back();
            } else {
                index = static_cast<std::uint32_t>(entities_.size());
                entities_.push_back(EntityRecord{1u, false, nullptr, nullptr, 0});
            }
            auto& rec = entities_[index];
            if (rec.generation == 0) {
                rec.generation = 1;
            }
            const EntityId id{index, rec.generation};
            auto [chunk, row] = allocateRow(arch, id);
            bool allConstructed = false;
            try {
                allConstructed = constructBatchRow<Ts...>(*chunk, row, cols, std::index_sequence_for<Ts...>{}, initFn, i, id);
            } catch (...) {
                freeRow(arch, chunk, row, allConstructed);
                freeSlots_.push_back(index);
                throw;
            }
            rec.alive = true;
            rec.archetype = arch;
            rec.chunk = chunk;
            rec.row = row;
            ++aliveCount_;
        }
    }

    template <typename T>
    void remove(EntityId entity) {
        if (!isAlive(entity)) {
            return;
        }
        const ComponentId cid = ComponentRegistry::idOf<T>();
        auto& loc = entities_[entity.index];
        if (!loc.archetype->signature.has(cid)) {
            return;
        }

        Signature nextSig = loc.archetype->signature;
        nextSig.clear(cid);
        Archetype* dstArch = getOrCreateArchetype(nextSig);
        auto [dstChunk, dstRow] = allocateRow(dstArch, entity);

        moveSharedColumns(loc.archetype, loc.chunk, loc.row, dstArch, dstChunk, dstRow);
        freeRow(loc.archetype, loc.chunk, loc.row, true);

        loc.archetype = dstArch;
        loc.chunk = dstChunk;
        loc.row = dstRow;
    }

    template <typename T>
    [[nodiscard]] bool has(EntityId entity) const noexcept {
        if (!isAlive(entity)) {
            return false;
        }
        const ComponentId cid = ComponentRegistry::idOf<T>();
        return entities_[entity.index].archetype->signature.has(cid);
    }

    template <typename T>
    [[nodiscard]] T* tryGet(EntityId entity) noexcept {
        if (!isAlive(entity)) {
            return nullptr;
        }
        const auto& loc = entities_[entity.index];
        const ComponentId cid = ComponentRegistry::idOf<T>();
        const std::int16_t col = loc.archetype->columnIndex(cid);
        if (col < 0) {
            return nullptr;
        }
        return reinterpret_cast<T*>(loc.chunk->columnPtrs[static_cast<std::size_t>(col)]) + loc.row;
    }

    template <typename T>
    [[nodiscard]] const T* tryGet(EntityId entity) const noexcept {
        return const_cast<World*>(this)->tryGet<T>(entity);
    }

    template <typename T>
    [[nodiscard]] T& get(EntityId entity) {
        return *tryGet<T>(entity);
    }

    template <typename T>
    [[nodiscard]] const T& get(EntityId entity) const {
        return *tryGet<T>(entity);
    }

    template <typename... Ts, typename Fn>
    void each(Fn&& fn) {
        eachFiltered<Ts...>(Without<>{}, std::forward<Fn>(fn));
    }

    template <typename... Ts, typename... Excludes, typename Fn>
    void eachFiltered(Without<Excludes...>, Fn&& fn) {
        const auto& matches = matchingArchetypes<Ts...>(Without<Excludes...>{});
        const std::array<ComponentId, sizeof...(Ts)> ids{ComponentRegistry::idOf<Ts>()...};

        for (Archetype* arch : matches) {
            std::array<std::int16_t, sizeof...(Ts)> cols{};
            for (std::size_t i = 0; i < sizeof...(Ts); ++i) {
                cols[i] = arch->columnIndex(ids[i]);
            }
            for (const auto& chunkPtr : arch->chunks) {
                const std::uint32_t n = chunkPtr->count;
                if (n == 0) {
                    continue;
                }
                const auto* ents = chunkPtr->entities.data();
                callChunk<Ts...>(*chunkPtr, ents, n, cols, std::index_sequence_for<Ts...>{}, fn);
            }
        }
    }

    template <typename... Ts, typename Fn>
    void parallelEach(Jobs::JobSystem& jobs, Fn&& fn) {
        const auto& matches = matchingArchetypes<Ts...>(Without<>{});
        const std::array<ComponentId, sizeof...(Ts)> ids{ComponentRegistry::idOf<Ts>()...};

        for (Archetype* arch : matches) {
            std::array<std::int16_t, sizeof...(Ts)> cols{};
            for (std::size_t i = 0; i < sizeof...(Ts); ++i) {
                cols[i] = arch->columnIndex(ids[i]);
            }
            jobs.parallelFor(arch->chunks.size(), 1, [&](std::size_t begin, std::size_t end) {
                for (std::size_t c = begin; c < end; ++c) {
                    auto& chunk = *arch->chunks[c];
                    const std::uint32_t n = chunk.count;
                    if (n > 0) {
                        callChunk<Ts...>(chunk, chunk.entities.data(), n, cols,
                                         std::index_sequence_for<Ts...>{}, fn);
                    }
                }
            });
        }
    }

    [[nodiscard]] std::vector<EntityId> allAliveEntities() const;

private:
    struct EntityRecord {
        std::uint32_t generation = 0;
        bool alive = false;
        Archetype* archetype = nullptr;
        ArchetypeChunk* chunk = nullptr;
        std::uint32_t row = 0;
    };

    struct QueryKey {
        Signature includeSig;
        Signature excludeSig;

        [[nodiscard]] bool operator==(const QueryKey& other) const noexcept {
            return includeSig == other.includeSig && excludeSig == other.excludeSig;
        }
    };

    struct QueryKeyHash {
        std::size_t operator()(const QueryKey& k) const noexcept {
            const std::uint64_t h1 = static_cast<std::uint64_t>(SignatureHash{}(k.includeSig));
            const std::uint64_t h2 = static_cast<std::uint64_t>(SignatureHash{}(k.excludeSig));
            const std::uint64_t combined =
                h1 ^ (h2 * 0xbf58476d1ce4e5b9ULL + 0x9e3779b97f4a7c15ULL + (h1 << 6u) + (h1 >> 2u));
            return static_cast<std::size_t>(combined ^ (combined >> 32u));
        }
    };

    struct QueryCacheEntry {
        std::size_t seenArchetypes = 0;
        std::vector<Archetype*> matches;
    };

    template <typename... Ts, typename... Excludes>
    std::vector<Archetype*> matchingArchetypes(Without<Excludes...>) {
        Signature includeSig{};
        (includeSig.set(ComponentRegistry::idOf<Ts>()), ...);
        Signature excludeSig{};
        (excludeSig.set(ComponentRegistry::idOf<Excludes>()), ...);

        const QueryKey key{includeSig, excludeSig};
        std::lock_guard<std::mutex> lock(queryCacheMutex_);
        auto& entry = queryCache_[key];
        if (entry.seenArchetypes != archetypes_.size()) {
            entry.matches.clear();
            for (const auto& arch : archetypes_) {
                if (arch->signature.containsAll(includeSig) &&
                    !arch->signature.intersects(excludeSig)) {
                    entry.matches.push_back(arch.get());
                }
            }
            entry.seenArchetypes = archetypes_.size();
        }
        return entry.matches;
    }

    template <typename... Ts, std::size_t... Is, typename Fn>
    static bool constructBatchRow(ArchetypeChunk& chunk,
                                  std::uint32_t row,
                                  const std::array<std::int16_t, sizeof...(Ts)>& cols,
                                  std::index_sequence<Is...>,
                                  Fn& initFn,
                                  std::size_t seqIndex,
                                  EntityId id) {
        std::tuple<Ts*...> ptrs{
            (reinterpret_cast<Ts*>(chunk.columnPtrs[static_cast<std::size_t>(cols[Is])]) + row)...};
        std::size_t built = 0;
        try {
            ((new (std::get<Is>(ptrs)) Ts(), ++built), ...);
        } catch (...) {
            ((Is < built ? std::destroy_at(std::get<Is>(ptrs)) : void()), ...);
            throw;
        }
        initFn(seqIndex, id, *std::get<Is>(ptrs)...);
        return true;
    }

    template <typename... Ts, std::size_t... Is, typename Fn>
    static void callChunk(ArchetypeChunk& chunk,
                          const EntityId* ents,
                          std::uint32_t count,
                          const std::array<std::int16_t, sizeof...(Ts)>& cols,
                          std::index_sequence<Is...>,
                          Fn& fn) {
        std::tuple<Ts*...> ptrs{
            reinterpret_cast<Ts*>(chunk.columnPtrs[static_cast<std::size_t>(cols[Is])])...};
        for (std::uint32_t row = 0; row < count; ++row) {
            fn(ents[row], std::get<Is>(ptrs)[row]...);
        }
    }

    Archetype* getOrCreateArchetype(const Signature& sig);
    std::pair<ArchetypeChunk*, std::uint32_t> allocateRow(Archetype* arch, EntityId entity);
    void freeRow(Archetype* arch, ArchetypeChunk* chunk, std::uint32_t row, bool destructAll);
    void moveSharedColumns(Archetype* srcArch,
                           ArchetypeChunk* srcChunk,
                           std::uint32_t srcRow,
                           Archetype* dstArch,
                           ArchetypeChunk* dstChunk,
                           std::uint32_t dstRow);

    std::vector<EntityRecord> entities_;
    std::vector<std::uint32_t> freeSlots_;
    std::size_t aliveCount_ = 0;
    std::uint64_t currentTick_ = 1;

    std::vector<std::unique_ptr<Archetype>> archetypes_;
    std::unordered_map<Signature, Archetype*, SignatureHash> sigToArchetype_;
    mutable std::mutex queryCacheMutex_;
    std::unordered_map<QueryKey, QueryCacheEntry, QueryKeyHash> queryCache_;
};

/// Schedules ECS systems with automatic read/write dependency batching.
class SystemScheduler {
public:
    struct SystemDesc {
        std::string name;
        Signature readMask;
        Signature writeMask;
        std::function<void(World&, double dt)> execute;
    };

    void addSystem(SystemDesc desc);
    void run(World& world, double dt, Jobs::JobSystem* jobs = nullptr);
    [[nodiscard]] std::size_t systemCount() const noexcept { return systems_.size(); }

private:
    std::vector<SystemDesc> systems_;
};

inline void CommandBuffer::destroyEntity(EntityId entity) {
    ops_.push_back([entity](World& w) { w.destroyEntity(entity); });
}

template <typename T>
inline void CommandBuffer::addComponent(EntityId entity, T value) {
    ops_.push_back([entity, v = std::move(value)](World& w) mutable {
        w.add<T>(entity, std::move(v));
    });
}

template <typename T>
inline void CommandBuffer::removeComponent(EntityId entity) {
    ops_.push_back([entity](World& w) { w.remove<T>(entity); });
}

} // namespace Matrix::ECS
