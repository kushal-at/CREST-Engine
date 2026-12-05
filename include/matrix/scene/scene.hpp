#pragma once

#include "matrix/core/result.hpp"
#include "matrix/ecs/components.hpp"
#include "matrix/ecs/ecs.hpp"
#include "matrix/renderer2d/renderer2d.hpp"
#include "matrix/renderer3d/mesh.hpp"
#include "matrix/renderer3d/renderer3d.hpp"
#include "matrix/sound/sound_engine.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Matrix {

struct PrefabEntityTemplate {
    std::string name;
    std::int32_t parentTemplateIndex = -1;
    ECS::Transform2D transform{};
    bool hasSprite = false;
    ECS::SpriteComponent sprite{};
    bool hasRigidBody = false;
    Physics2D::RigidBody2DComponent rigidBody{};
    std::uint64_t tags = 0;
};

struct Prefab {
    std::uint32_t schemaVersion = 1;
    std::string name;
    std::vector<PrefabEntityTemplate> entities;
};

struct WorldPartitionCell {
    std::int32_t cellX = 0;
    std::int32_t cellY = 0;
    bool loaded = false;
    std::vector<ECS::EntityId> entities;
};

class WorldPartition {
public:
    explicit WorldPartition(float cellSize = 512.0f) noexcept : cellSize_(cellSize) {}

    [[nodiscard]] std::pair<std::int32_t, std::int32_t> cellForPosition(Vec2 pos) const noexcept;
    void assignEntity(ECS::EntityId entity, Vec2 pos);
    [[nodiscard]] std::vector<std::pair<std::int32_t, std::int32_t>> activeCellsAround(
        Vec2 center, float radius) const;
    [[nodiscard]] std::size_t cellCount() const noexcept { return cells_.size(); }

private:
    static std::uint64_t packCell(std::int32_t cx, std::int32_t cy) noexcept;

    float cellSize_ = 512.0f;
    std::unordered_map<std::uint64_t, WorldPartitionCell> cells_;
};

/// Scene runtime managing entities, hierarchies, prefabs, world partitioning,
/// undoable edits, and human-readable + binary serialization.
class Scene {
public:
    static constexpr std::uint32_t kCurrentSchemaVersion = 1;

    explicit Scene(std::string name = "UntitledScene");
    ~Scene();

    [[nodiscard]] const std::string& name() const noexcept { return name_; }
    void setName(std::string name) { name_ = std::move(name); }

    [[nodiscard]] ECS::World& world() noexcept { return world_; }
    [[nodiscard]] const ECS::World& world() const noexcept { return world_; }

    ECS::EntityId createEntity(std::string name = "Entity",
                               ECS::EntityId parent = ECS::EntityId::null());
    void destroyEntityRecursive(ECS::EntityId entity);

    Result<void> setParent(ECS::EntityId child, ECS::EntityId newParent);
    [[nodiscard]] ECS::EntityId findByName(std::string_view name) const;
    [[nodiscard]] std::vector<ECS::EntityId> childrenOf(ECS::EntityId parent) const;

    void updateTransforms();
    void updateAnimations(float dtSeconds);
    void updateAudio(Sound::SoundEngine& soundEngine, float dtSeconds);
    void render(Renderer2D& renderer);
    void render3D(Renderer3D& renderer);
    void clearTextureCache() noexcept;
    void clearCache3D() noexcept;
    [[nodiscard]] bool has3DContent() const noexcept;

    std::vector<ECS::EntityId> instantiatePrefab(const Prefab& prefab, Vec2 offset = {0.0f, 0.0f});
    void mergeAdditive(const Scene& other);

    // Undo/Redo support for editor transforms
    void applyTransformEdit(ECS::EntityId entity, const ECS::Transform2D& newTransform);
    bool undo();
    bool redo();
    [[nodiscard]] std::size_t undoDepth() const noexcept { return undoStack_.size(); }
    [[nodiscard]] std::size_t redoDepth() const noexcept { return redoStack_.size(); }

    // Human-readable .matrixscene text format
    [[nodiscard]] std::string serializeToText() const;
    Result<void> deserializeFromText(std::string_view text);
    Result<void> saveTextFile(const std::string& path) const;
    Result<void> loadTextFile(const std::string& path);

    // Optimized binary runtime format (.matrixscene.bin)
    [[nodiscard]] std::vector<std::uint8_t> serializeToBinary() const;
    Result<void> deserializeFromBinary(const std::uint8_t* data, std::size_t sizeBytes);

private:
    struct TransformUndoEntry {
        ECS::EntityId entity;
        ECS::Transform2D before;
        ECS::Transform2D after;
    };

    void updateTransformRecursive(ECS::EntityId entity,
                                  const ECS::Transform2D* parentWorld);
    void updateTransform3DRecursive(ECS::EntityId entity,
                                    const ECS::Transform3D* parentWorld);
    void detachFromParent(ECS::EntityId child);
    bool isAncestor(ECS::EntityId potentialAncestor, ECS::EntityId node) const;

    std::string name_;
    ECS::World world_;
    std::vector<TransformUndoEntry> undoStack_;
    std::vector<TransformUndoEntry> redoStack_;
    std::unordered_map<std::string, Texture2D> textureCache_;
    std::unordered_set<std::string> failedTextures_;
    Renderer2D* cachedRenderer_ = nullptr;
    std::shared_ptr<const bool> cachedRendererAlive_;

    struct CachedGlbSubMesh3D {
        Mesh3D mesh{};
        Material3D material{};
        bool isSkinned = false;
    };

    struct CachedGlbAsset3D {
        Skeleton3D skeleton;
        std::vector<AnimationClip3D> animations;
        std::vector<CachedGlbSubMesh3D> submeshes;
        std::vector<Texture2D> ownedTextures;
    };

    std::unordered_map<std::string, Texture2D> textureCache3D_;
    std::unordered_set<std::string> failedTextures3D_;
    std::unordered_map<std::string, Mesh3D> meshCache3D_;
    std::unordered_map<std::string, CachedGlbAsset3D> glbCache3D_;
    std::unordered_set<std::string> failedMeshes3D_;
    Renderer3D* cachedRenderer3D_ = nullptr;
    std::shared_ptr<const bool> cachedRenderer3DAlive_;
    std::vector<ECS::EntityId> transformRootsScratch_;
};

} // namespace Matrix
