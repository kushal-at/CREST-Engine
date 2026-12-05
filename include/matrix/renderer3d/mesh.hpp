#pragma once

#include "matrix/core/result.hpp"
#include "matrix/math/math3d.hpp"
#include "matrix/renderer/rhi_types.hpp"
#include "matrix/renderer3d/skeleton3d.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace Matrix {

struct Vertex3D {
    Vec3 position{0.0f, 0.0f, 0.0f};
    Vec3 normal{0.0f, 1.0f, 0.0f};
    Vec2 uv{0.0f, 0.0f};
    Vec3 tangent{1.0f, 0.0f, 0.0f};
    std::uint16_t joints[4] = {0, 0, 0, 0};
    float weights[4] = {1.0f, 0.0f, 0.0f, 0.0f};
};

struct Mesh3DData {
    std::vector<Vertex3D> vertices;
    std::vector<std::uint32_t> indices;
    Aabb3D bounds{};

    void recomputeBounds() noexcept;
    void recomputeTangents() noexcept;
};

struct Mesh3D {
    RHI::BufferHandle vertexBuffer{};
    RHI::BufferHandle indexBuffer{};
    std::uint32_t indexCount = 0;
    Aabb3D bounds{};

    [[nodiscard]] bool isValid() const noexcept {
        return vertexBuffer.isValid() && indexBuffer.isValid() && indexCount > 0;
    }
};

struct GlbSubMesh {
    std::string nodeName;
    std::string materialName;
    Mesh3DData geometry;
    Mat4 nodeWorldTransform = Mat4::identity();
    Color baseColorFactor = Color::white();
    Color emissiveFactor = Color::black();
    float metallicFactor = 0.0f;
    float roughnessFactor = 0.7f;
    bool doubleSided = false;
    bool alphaBlend = false;
    float alphaCutoff = 0.0f;
    bool hasMetallicRoughnessTexture = false;
    bool isSkinned = false;
    std::string textureUri;
    std::vector<std::uint8_t> embeddedTextureBytes;
    std::string normalTextureUri;
    std::vector<std::uint8_t> embeddedNormalTextureBytes;
    std::string metallicRoughnessTextureUri;
    std::vector<std::uint8_t> embeddedMetallicRoughnessTextureBytes;
    std::string occlusionTextureUri;
    std::vector<std::uint8_t> embeddedOcclusionTextureBytes;
    std::string emissiveTextureUri;
    std::vector<std::uint8_t> embeddedEmissiveTextureBytes;
};

struct GlbRiggedAsset {
    std::vector<GlbSubMesh> submeshes;
    Skeleton3D skeleton;
    std::vector<AnimationClip3D> animations;
    Mat4 armatureTransform = Mat4::identity();
};

class MeshBuilder {
public:
    [[nodiscard]] static Mesh3DData createCube(float size = 1.0f);
    [[nodiscard]] static Mesh3DData createPlane(float width = 10.0f,
                                              float depth = 10.0f,
                                              std::uint32_t subdivisions = 1);
    [[nodiscard]] static Mesh3DData createSphere(float radius = 0.5f,
                                               std::uint32_t slices = 24,
                                               std::uint32_t stacks = 16);
    [[nodiscard]] static Mesh3DData createCapsule(float radius = 0.4f,
                                                float halfHeight = 0.5f,
                                                std::uint32_t slices = 20,
                                                std::uint32_t rings = 6);
    [[nodiscard]] static Mesh3DData createCylinder(float radius = 0.5f,
                                                 float height = 1.0f,
                                                 std::uint32_t slices = 24);
    [[nodiscard]] static Result<Mesh3DData> loadObjFromMemory(const std::uint8_t* bytes,
                                                              std::size_t sizeBytes);
    [[nodiscard]] static Result<Mesh3DData> loadObjFile(const std::string& path);

    [[nodiscard]] static Result<std::vector<GlbSubMesh>> loadGlbFromMemory(const std::uint8_t* bytes,
                                                                           std::size_t sizeBytes);
    [[nodiscard]] static Result<std::vector<GlbSubMesh>> loadGlbFile(const std::string& path);

    [[nodiscard]] static Result<GlbRiggedAsset> loadGlbRiggedFromMemory(const std::uint8_t* bytes,
                                                                        std::size_t sizeBytes);
    [[nodiscard]] static Result<GlbRiggedAsset> loadGlbRiggedFile(const std::string& path);

    [[nodiscard]] static Result<GlbRiggedAsset> loadGltfFromMemory(const std::uint8_t* bytes,
                                                                     std::size_t sizeBytes,
                                                                     const std::string& baseDir = {},
                                                                     bool bakeNodeTransforms = true);
    [[nodiscard]] static Result<GlbRiggedAsset> loadGltfFile(const std::string& path,
                                                               bool bakeNodeTransforms = true);
};

} // namespace Matrix
