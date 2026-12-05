#include "matrix/ecs/ecs.hpp"

#include <cstdlib>
#include <new>

namespace Matrix::ECS {

ComponentRegistry& ComponentRegistry::instance() noexcept {
    static ComponentRegistry reg;
    return reg;
}

ArchetypeChunk::~ArchetypeChunk() {
    if (rawStorage != nullptr) {
        ::operator delete(rawStorage, std::align_val_t{storageAlignment});
        Memory::Tracker::recordFree(Memory::Tag::ECS, storageBytes);
        rawStorage = nullptr;
    }
}

ArchetypeChunk::ArchetypeChunk(ArchetypeChunk&& other) noexcept
    : entities(other.entities),
      columnPtrs(std::move(other.columnPtrs)),
      columnChangeTicks(std::move(other.columnChangeTicks)),
      rawStorage(other.rawStorage),
      storageBytes(other.storageBytes),
      storageAlignment(other.storageAlignment),
      chunkIndex(other.chunkIndex),
      count(other.count) {
    other.rawStorage = nullptr;
    other.storageBytes = 0;
    other.storageAlignment = 64;
    other.chunkIndex = 0;
    other.count = 0;
}

ArchetypeChunk& ArchetypeChunk::operator=(ArchetypeChunk&& other) noexcept {
    if (this != &other) {
        if (rawStorage != nullptr) {
            ::operator delete(rawStorage, std::align_val_t{storageAlignment});
            Memory::Tracker::recordFree(Memory::Tag::ECS, storageBytes);
        }
        entities = other.entities;
        columnPtrs = std::move(other.columnPtrs);
        columnChangeTicks = std::move(other.columnChangeTicks);
        rawStorage = other.rawStorage;
        storageBytes = other.storageBytes;
        storageAlignment = other.storageAlignment;
        chunkIndex = other.chunkIndex;
        count = other.count;
        other.rawStorage = nullptr;
        other.storageBytes = 0;
        other.storageAlignment = 64;
        other.chunkIndex = 0;
        other.count = 0;
    }
    return *this;
}

Archetype::Archetype() {
    idToColumn.fill(-1);
}

World::World() {
    // Ensure empty archetype exists at index 0
    (void)getOrCreateArchetype(Signature{});
}

World::~World() {
    for (auto& arch : archetypes_) {
        const auto& reg = ComponentRegistry::instance();
        for (auto& chunk : arch->chunks) {
            for (std::size_t col = 0; col < arch->componentIds.size(); ++col) {
                const auto& info = reg.get(arch->componentIds[col]);
                std::uint8_t* base = chunk->columnPtrs[col];
                for (std::uint32_t row = 0; row < chunk->count; ++row) {
                    info.destruct(base + static_cast<std::size_t>(row) * info.size);
                }
            }
            chunk->count = 0;
        }
    }
}

EntityId World::createEntity() {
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

    Archetype* rootArch = archetypes_[0].get();
    auto [chunk, row] = allocateRow(rootArch, id);
    rec.alive = true;
    rec.archetype = rootArch;
    rec.chunk = chunk;
    rec.row = row;
    ++aliveCount_;
    return id;
}

void World::destroyEntity(EntityId entity) {
    if (!isAlive(entity)) {
        return;
    }
    auto& rec = entities_[entity.index];
    freeRow(rec.archetype, rec.chunk, rec.row, true);
    rec.alive = false;
    rec.archetype = nullptr;
    rec.chunk = nullptr;
    rec.row = 0;
    ++rec.generation;
    if (rec.generation == 0) {
        rec.generation = 1;
    }
    freeSlots_.push_back(entity.index);
    --aliveCount_;
}

bool World::isAlive(EntityId entity) const noexcept {
    if (entity.isNull() || entity.index >= entities_.size()) {
        return false;
    }
    const auto& rec = entities_[entity.index];
    return rec.alive && rec.generation == entity.generation;
}

std::vector<EntityId> World::allAliveEntities() const {
    std::vector<EntityId> out;
    out.reserve(aliveCount_);
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(entities_.size()); ++i) {
        if (entities_[i].alive) {
            out.push_back(EntityId{i, entities_[i].generation});
        }
    }
    return out;
}

Archetype* World::getOrCreateArchetype(const Signature& sig) {
    if (auto it = sigToArchetype_.find(sig); it != sigToArchetype_.end()) {
        return it->second;
    }

    auto arch = std::make_unique<Archetype>();
    arch->signature = sig;

    const auto& reg = ComponentRegistry::instance();
    std::size_t offset = 0;
    std::size_t maxAlign = 64;
    for (ComponentId cid = 0; cid < static_cast<ComponentId>(reg.count()); ++cid) {
        if (!sig.has(cid)) {
            continue;
        }
        const auto& info = reg.get(cid);
        const std::size_t align = std::max<std::size_t>(16, info.alignment);
        maxAlign = std::max(maxAlign, align);
        offset = (offset + align - 1u) & ~(align - 1u);
        arch->idToColumn[cid] = static_cast<std::int16_t>(arch->componentIds.size());
        arch->componentIds.push_back(cid);
        arch->columnOffsets.push_back(offset);
        offset += info.size * kChunkCapacity;
    }
    arch->chunkAlignment = maxAlign;
    const std::size_t minBytes = std::max<std::size_t>(64, offset);
    arch->chunkStorageBytes = (minBytes + maxAlign - 1u) & ~(maxAlign - 1u);

    Archetype* raw = arch.get();
    sigToArchetype_[sig] = raw;
    archetypes_.push_back(std::move(arch));
    return raw;
}

std::pair<ArchetypeChunk*, std::uint32_t> World::allocateRow(Archetype* arch, EntityId entity) {
    ArchetypeChunk* target = nullptr;
    const std::size_t chunkCount = arch->chunks.size();
    for (std::size_t i = std::min(arch->firstFreeChunkHint, chunkCount); i < chunkCount; ++i) {
        auto& ch = arch->chunks[i];
        if (ch->count < kChunkCapacity) {
            target = ch.get();
            arch->firstFreeChunkHint = i;
            break;
        }
    }
    if (target == nullptr) {
        auto chunk = std::make_unique<ArchetypeChunk>();
        chunk->storageBytes = arch->chunkStorageBytes;
        chunk->storageAlignment = arch->chunkAlignment;
        chunk->chunkIndex = static_cast<std::uint32_t>(arch->chunks.size());
        chunk->rawStorage = static_cast<std::uint8_t*>(
            ::operator new(chunk->storageBytes, std::align_val_t{chunk->storageAlignment}));
        Memory::Tracker::recordAlloc(Memory::Tag::ECS, chunk->storageBytes);

        chunk->columnPtrs.resize(arch->componentIds.size());
        chunk->columnChangeTicks.assign(arch->componentIds.size(), currentTick_);
        for (std::size_t i = 0; i < arch->componentIds.size(); ++i) {
            chunk->columnPtrs[i] = chunk->rawStorage + arch->columnOffsets[i];
        }
        target = chunk.get();
        arch->firstFreeChunkHint = arch->chunks.size();
        arch->chunks.push_back(std::move(chunk));
    }

    const std::uint32_t row = target->count++;
    target->entities[row] = entity;
    if (target->count == kChunkCapacity && arch->firstFreeChunkHint == target->chunkIndex) {
        ++arch->firstFreeChunkHint;
    }
    return {target, row};
}

void World::freeRow(Archetype* arch, ArchetypeChunk* chunk, std::uint32_t row, bool destructAll) {
    const std::uint32_t lastRow = chunk->count - 1u;
    const auto& reg = ComponentRegistry::instance();

    if (row == lastRow) {
        if (destructAll) {
            for (std::size_t c = 0; c < arch->componentIds.size(); ++c) {
                const auto& info = reg.get(arch->componentIds[c]);
                info.destruct(chunk->columnPtrs[c] + static_cast<std::size_t>(row) * info.size);
            }
        }
        --chunk->count;
    } else {
        const EntityId movedEntity = chunk->entities[lastRow];
        chunk->entities[row] = movedEntity;
        entities_[movedEntity.index].row = row;

        for (std::size_t c = 0; c < arch->componentIds.size(); ++c) {
            const auto& info = reg.get(arch->componentIds[c]);
            std::uint8_t* dstPtr = chunk->columnPtrs[c] + static_cast<std::size_t>(row) * info.size;
            std::uint8_t* srcPtr = chunk->columnPtrs[c] + static_cast<std::size_t>(lastRow) * info.size;
            info.moveAssign(dstPtr, srcPtr);
            if (destructAll) {
                info.destruct(srcPtr);
            }
        }
        --chunk->count;
    }

    arch->firstFreeChunkHint = std::min<std::size_t>(arch->firstFreeChunkHint, chunk->chunkIndex);

    // Reclaim excess empty chunks while keeping at most 1 spare chunk to avoid churn
    if (chunk->count == 0 && arch->chunks.size() > 1) {
        std::size_t emptyChunks = 0;
        for (const auto& ch : arch->chunks) {
            if (ch->count == 0) {
                ++emptyChunks;
            }
        }
        if (emptyChunks > 1) {
            for (std::size_t i = 0; i < arch->chunks.size(); ++i) {
                if (arch->chunks[i].get() == chunk) {
                    arch->chunks.erase(arch->chunks.begin() + static_cast<std::ptrdiff_t>(i));
                    for (std::size_t j = i; j < arch->chunks.size(); ++j) {
                        arch->chunks[j]->chunkIndex = static_cast<std::uint32_t>(j);
                    }
                    if (arch->firstFreeChunkHint > arch->chunks.size()) {
                        arch->firstFreeChunkHint = arch->chunks.size();
                    }
                    break;
                }
            }
        }
    }
}

void World::moveSharedColumns(Archetype* srcArch,
                              ArchetypeChunk* srcChunk,
                              std::uint32_t srcRow,
                              Archetype* dstArch,
                              ArchetypeChunk* dstChunk,
                              std::uint32_t dstRow) {
    const auto& reg = ComponentRegistry::instance();
    for (std::size_t sc = 0; sc < srcArch->componentIds.size(); ++sc) {
        const ComponentId cid = srcArch->componentIds[sc];
        const std::int16_t dc = dstArch->columnIndex(cid);
        if (dc < 0) {
            continue;
        }
        const auto& info = reg.get(cid);
        std::uint8_t* srcPtr = srcChunk->columnPtrs[sc] + static_cast<std::size_t>(srcRow) * info.size;
        std::uint8_t* dstPtr =
            dstChunk->columnPtrs[static_cast<std::size_t>(dc)] + static_cast<std::size_t>(dstRow) * info.size;
        info.moveConstruct(dstPtr, srcPtr);
    }
}

void SystemScheduler::addSystem(SystemDesc desc) {
    systems_.push_back(std::move(desc));
}

void SystemScheduler::run(World& world, double dt, Jobs::JobSystem* jobs) {
    if (jobs == nullptr || !jobs->isInitialized() || systems_.size() <= 1) {
        for (auto& sys : systems_) {
            if (sys.execute) {
                sys.execute(world, dt);
            }
        }
        return;
    }

    // Build topological conflict graph (earlier systems with read/write conflicts precede later ones)
    const std::size_t n = systems_.size();
    std::vector<std::vector<std::size_t>> dependents(n);
    std::vector<std::uint32_t> inDegree(n, 0);

    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = i + 1; j < n; ++j) {
            const bool conflict = systems_[i].writeMask.intersects(systems_[j].readMask) ||
                                  systems_[i].writeMask.intersects(systems_[j].writeMask) ||
                                  systems_[i].readMask.intersects(systems_[j].writeMask);
            if (conflict) {
                dependents[i].push_back(j);
                ++inDegree[j];
            }
        }
    }

    std::vector<std::size_t> ready;
    for (std::size_t i = 0; i < n; ++i) {
        if (inDegree[i] == 0) {
            ready.push_back(i);
        }
    }

    while (!ready.empty()) {
        if (ready.size() == 1) {
            const std::size_t idx = ready[0];
            if (systems_[idx].execute) {
                systems_[idx].execute(world, dt);
            }
        } else {
            std::vector<Jobs::JobHandle> handles;
            handles.reserve(ready.size());
            for (std::size_t idx : ready) {
                auto* sysPtr = &systems_[idx];
                handles.push_back(jobs->schedule([sysPtr, &world, dt]() {
                    if (sysPtr->execute) {
                        sysPtr->execute(world, dt);
                    }
                }));
            }
            for (const auto& h : handles) {
                jobs->wait(h);
            }
        }

        std::vector<std::size_t> nextReady;
        for (std::size_t idx : ready) {
            for (std::size_t dep : dependents[idx]) {
                if (--inDegree[dep] == 0) {
                    nextReady.push_back(dep);
                }
            }
        }
        ready = std::move(nextReady);
    }
}

} // namespace Matrix::ECS
