#include "city_world.hpp"

#include "matrix/core/asset_pack.hpp"
#include "matrix/core/logger.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>

namespace HorizonCity {

namespace {

constexpr float kPi = 3.14159265359f;
constexpr float kTwoPi = 6.28318530718f;
constexpr std::uint32_t kCityStaticLayer = 1u;
constexpr std::uint32_t kTrafficLayer = 4u;

std::string toLowerAscii(std::string s) {
    for (char& ch : s) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return s;
}

std::uint32_t hashDeterministic(std::int32_t a, std::int32_t b, std::int32_t c = 0) noexcept {
    std::uint32_t h = static_cast<std::uint32_t>(a) * 374761393u +
                      static_cast<std::uint32_t>(b) * 668265263u +
                      static_cast<std::uint32_t>(c) * 1442695041u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    return h ^ (h >> 16u);
}

Matrix::Mat4 invertNormal3x3(const Matrix::Mat4& mat) noexcept {
    Matrix::Mat4 out = Matrix::Mat4::identity();
    const float* m = mat.m.data();
    const float c00 = m[5] * m[10] - m[9] * m[6];
    const float c01 = -(m[1] * m[10] - m[9] * m[2]);
    const float c02 = m[1] * m[6] - m[5] * m[2];
    const float c10 = -(m[4] * m[10] - m[8] * m[6]);
    const float c11 = m[0] * m[10] - m[8] * m[2];
    const float c12 = -(m[0] * m[6] - m[4] * m[2]);
    const float c20 = m[4] * m[9] - m[8] * m[5];
    const float c21 = -(m[0] * m[9] - m[8] * m[1]);
    const float c22 = m[0] * m[5] - m[4] * m[1];
    const float det = m[0] * c00 + m[4] * c01 + m[8] * c02;
    if (std::abs(det) > 1e-8f) {
        const float inv = 1.0f / det;
        out.m[0] = c00 * inv; out.m[4] = c01 * inv; out.m[8]  = c02 * inv;
        out.m[1] = c10 * inv; out.m[5] = c11 * inv; out.m[9]  = c12 * inv;
        out.m[2] = c20 * inv; out.m[6] = c21 * inv; out.m[10] = c22 * inv;
    }
    return out;
}

Matrix::Mat4 stripTranslation(const Matrix::Mat4& m) noexcept {
    Matrix::Mat4 out = m;
    out.m[12] = 0.0f;
    out.m[13] = 0.0f;
    out.m[14] = 0.0f;
    return out;
}

Matrix::Vec3 extractTranslation(const Matrix::Mat4& m) noexcept {
    return {m.m[12], m.m[13], m.m[14]};
}

} // namespace

void CityWorld::locateAssetRoots() {
    namespace fs = std::filesystem;

    // Mount AssetEngine-generated HUD & signage matrixpack
    const std::array<std::string, 5> packCandidates = {
        "horizon_hud.matrixpack",
        "horizon_city/horizon_hud.matrixpack",
        "examples/horizon_city/horizon_hud.matrixpack",
        "assets/horizon_hud.matrixpack",
        (fs::path(__FILE__).parent_path() / "horizon_hud.matrixpack").generic_string(),
    };
    for (const auto& p : packCandidates) {
        std::error_code ec;
        if (fs::exists(fs::path(p), ec) || Matrix::AssetVFS::exists(p)) {
            if (Matrix::AssetVFS::mountPackFile(p)) {
                break;
            }
        }
    }

    std::vector<fs::path> extCandidates;
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
    if (const char* envRoot = std::getenv("CREST_EXTERNAL_ASSETS")) {
        if (*envRoot != '\0') extCandidates.emplace_back(envRoot);
    }
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
    extCandidates.emplace_back("external");
    extCandidates.emplace_back("assets/external");
    extCandidates.emplace_back("C:/gamedev/game assets");
    extCandidates.emplace_back("C:/GameDev/Game Assets");

    for (const auto& cand : extCandidates) {
        std::error_code ec;
        const auto carCheck = cand / "3D/Cars/Models/Car_01.glb";
        const auto roadCheck = cand / "3D/Downtown City MegaKit/Exports/glTF (Godot)/Street_4Lane.gltf";
        const bool onDisk = fs::exists(carCheck, ec) && fs::exists(roadCheck, ec);
        const bool inVfs = Matrix::AssetVFS::exists(carCheck.generic_string()) &&
                           Matrix::AssetVFS::exists(roadCheck.generic_string());
        if (onDisk || inVfs) {
            externalRoot_ = cand.lexically_normal().generic_string();
            hasExternalAssets_ = true;
            break;
        }
    }

    if (hasExternalAssets_) {
        const fs::path foleyBase = fs::path(externalRoot_) / "Audio/Forest Floor Foley Vol. 1";
        std::error_code ec;
        const fs::path loopP = foleyBase / "Loops/Loop_Autumn_Woods_Crickets_Distant_Traffic.wav";
        const fs::path turfP = foleyBase / "Clips/Clip_Footsteps_On_Gravel_01.wav";
        if (fs::exists(loopP, ec) || Matrix::AssetVFS::exists(loopP.generic_string())) {
            foleyLoopPath_ = loopP.generic_string();
        }
        if (fs::exists(turfP, ec) || Matrix::AssetVFS::exists(turfP.generic_string())) {
            foleyTurfPath_ = turfP.generic_string();
        }
    }
}

Matrix::Texture2D CityWorld::loadCachedTexture(Matrix::Renderer3D& renderer,
                                               const std::string& uri,
                                               const std::vector<std::uint8_t>& embeddedBytes) {
    if (!uri.empty()) {
        if (auto it = textureCache_.find(uri); it != textureCache_.end()) {
            return it->second;
        }
        auto res = renderer.loadTextureFromFile(uri, Matrix::RHI::FilterMode::Linear);
        if (res) {
            textureCache_[uri] = res.value();
            return res.value();
        }
    }
    if (!embeddedBytes.empty()) {
        std::uint64_t fnv = 14695981039346656037ULL;
        for (std::uint8_t b : embeddedBytes) {
            fnv ^= b;
            fnv *= 1099511628211ULL;
        }
        const std::string key = "__emb_" + std::to_string(fnv) + "_" + std::to_string(embeddedBytes.size());
        if (auto it = textureCache_.find(key); it != textureCache_.end()) {
            return it->second;
        }
        auto imgRes = Matrix::ImageLoader::loadFromMemory(embeddedBytes.data(), embeddedBytes.size());
        if (imgRes) {
            const auto& img = imgRes.value();
            auto texRes = renderer.createTextureFromRgba(img.width, img.height, img.rgbaPixels.data(), Matrix::RHI::FilterMode::Linear);
            if (texRes) {
                textureCache_[key] = texRes.value();
                return texRes.value();
            }
        }
    }
    return {};
}

std::uint32_t CityWorld::internMaterial(const CityMaterialTemplate& tmpl) {
    for (std::size_t i = 0; i < materials_.size(); ++i) {
        const auto& m = materials_[i];
        const auto& a = m.baseMaterial;
        const auto& b = tmpl.baseMaterial;
        if (a.albedoTexture.handle == b.albedoTexture.handle &&
            a.normalTexture.handle == b.normalTexture.handle &&
            a.metallicRoughnessTexture.handle == b.metallicRoughnessTexture.handle &&
            a.emissiveTexture.handle == b.emissiveTexture.handle &&
            a.shadingMode == b.shadingMode &&
            a.alphaBlend == b.alphaBlend &&
            a.doubleSided == b.doubleSided &&
            a.sampleOcclusionFromOrmR == b.sampleOcclusionFromOrmR &&
            std::abs(a.metallic - b.metallic) < 1e-3f &&
            std::abs(a.roughness - b.roughness) < 1e-3f &&
            std::abs(a.clearcoat - b.clearcoat) < 1e-3f &&
            std::abs(a.alphaCutoff - b.alphaCutoff) < 1e-3f &&
            std::abs(a.albedoColor.r - b.albedoColor.r) < 1e-3f &&
            std::abs(a.albedoColor.g - b.albedoColor.g) < 1e-3f &&
            std::abs(a.albedoColor.b - b.albedoColor.b) < 1e-3f &&
            std::abs(a.albedoColor.a - b.albedoColor.a) < 1e-3f &&
            std::abs(a.emissiveIntensity - b.emissiveIntensity) < 1e-3f &&
            m.litInteriorNightGlow == tmpl.litInteriorNightGlow &&
            m.billboardGlow == tmpl.billboardGlow &&
            m.lampBulbGlow == tmpl.lampBulbGlow &&
            m.castShadows == tmpl.castShadows) {
            return static_cast<std::uint32_t>(i);
        }
    }
    materials_.push_back(tmpl);
    return static_cast<std::uint32_t>(materials_.size() - 1u);
}

std::uint32_t CityWorld::registerMaterialFromSub(Matrix::Renderer3D& renderer,
                                                 const Matrix::GlbSubMesh& sub,
                                                 bool isFoliage,
                                                 bool clearcoatPaint) {
    CityMaterialTemplate tmpl;
    auto& mat = tmpl.baseMaterial;
    mat.albedoColor = sub.baseColorFactor;
    mat.metallic = sub.metallicFactor;
    mat.roughness = sub.roughnessFactor;
    mat.doubleSided = sub.doubleSided || isFoliage;
    mat.alphaBlend = sub.alphaBlend;
    mat.alphaCutoff = (sub.alphaCutoff > 0.02f) ? sub.alphaCutoff : (isFoliage ? 0.42f : 0.01f);
    mat.rimIntensity = clearcoatPaint ? 0.35f : (isFoliage ? 0.16f : 0.18f);

    mat.albedoTexture = loadCachedTexture(renderer, sub.textureUri, sub.embeddedTextureBytes);
    mat.normalTexture = loadCachedTexture(renderer, sub.normalTextureUri, sub.embeddedNormalTextureBytes);
    mat.metallicRoughnessTexture = loadCachedTexture(renderer, sub.metallicRoughnessTextureUri, sub.embeddedMetallicRoughnessTextureBytes);
    mat.emissiveTexture = loadCachedTexture(renderer, sub.emissiveTextureUri, sub.embeddedEmissiveTextureBytes);

    const std::string lowMat = toLowerAscii(sub.materialName);
    const std::string lowUri = toLowerAscii(sub.textureUri);
    const std::string lowMrUri = toLowerAscii(sub.metallicRoughnessTextureUri);
    if (lowMrUri.find("orm") != std::string::npos) {
        mat.sampleOcclusionFromOrmR = true;
    }

    if (lowMat.find("glass") != std::string::npos) {
        mat.albedoColor = Matrix::Color{0.14f, 0.22f, 0.30f, 0.88f};
        mat.metallic = 0.28f;
        mat.roughness = 0.08f;
        mat.clearcoat = 0.95f;
        mat.alphaBlend = false;
    } else if (lowMat.find("mirror") != std::string::npos) {
        mat.metallic = 0.95f;
        mat.roughness = 0.05f;
        mat.clearcoat = 0.9f;
    } else if (lowMat.find("fakeinterior") != std::string::npos || lowUri.find("lit_interior") != std::string::npos) {
        mat.emissiveTexture = mat.albedoTexture;
        mat.emissiveColor = Matrix::Color{1.0f, 0.88f, 0.68f, 1.0f};
        mat.emissiveIntensity = 0.85f;
        tmpl.litInteriorNightGlow = true;
    } else if (lowMat.find("streetdecals") != std::string::npos) {
        mat.alphaBlend = true;
        mat.roughness = 0.65f;
        tmpl.castShadows = false;
    } else if (lowMat.find("asphalt") != std::string::npos) {
        mat.roughness = 0.72f;
        tmpl.castShadows = false;
    }

    if (sub.emissiveTextureUri.size() || !sub.embeddedEmissiveTextureBytes.empty() ||
        sub.emissiveFactor.r > 0.01f || sub.emissiveFactor.g > 0.01f || sub.emissiveFactor.b > 0.01f) {
        mat.emissiveColor = sub.emissiveFactor;
        if (mat.emissiveColor.r + mat.emissiveColor.g + mat.emissiveColor.b < 0.02f) {
            mat.emissiveColor = Matrix::Color::white();
        }
        mat.emissiveIntensity = 1.6f;
    }

    if (isFoliage && (lowUri.find("leaf") != std::string::npos || lowUri.find("leaves") != std::string::npos ||
                      lowMat.find("leaf") != std::string::npos || lowMat.find("leaves") != std::string::npos)) {
        mat.shadingMode = Matrix::MaterialShadingMode::FoliageWind;
        mat.windStrength = 0.95f;
        mat.alphaCutoff = 0.38f;
        mat.roughness = 0.76f;
    }

    if (clearcoatPaint && lowMat != "mirror") {
        mat.clearcoat = 0.92f;
        mat.roughness = std::min(mat.roughness, 0.28f);
    }

    return internMaterial(tmpl);
}

const CityWorld::PrefabAsset& CityWorld::loadPrefab(Matrix::Renderer3D& renderer,
                                                    const std::string& key,
                                                    const std::string& fullPath,
                                                    bool bakeTransforms,
                                                    bool isFoliage) {
    if (auto it = prefabs_.find(key); it != prefabs_.end()) {
        return it->second;
    }
    PrefabAsset asset;
    auto res = Matrix::MeshBuilder::loadGltfFile(fullPath, bakeTransforms);
    if (res) {
        asset.valid = true;
        Matrix::Vec3 mn{1e9f, 1e9f, 1e9f};
        Matrix::Vec3 mx{-1e9f, -1e9f, -1e9f};
        for (auto& sub : res.value().submeshes) {
            if (!sub.geometry.vertices.empty()) {
                mn.x = std::min(mn.x, sub.geometry.bounds.min.x);
                mn.y = std::min(mn.y, sub.geometry.bounds.min.y);
                mn.z = std::min(mn.z, sub.geometry.bounds.min.z);
                mx.x = std::max(mx.x, sub.geometry.bounds.max.x);
                mx.y = std::max(mx.y, sub.geometry.bounds.max.y);
                mx.z = std::max(mx.z, sub.geometry.bounds.max.z);
            }
            PrefabPrimitive p;
            p.geometry = std::move(sub.geometry);
            p.materialId = registerMaterialFromSub(renderer, sub, isFoliage, false);
            p.nodeName = std::move(sub.nodeName);
            p.materialName = std::move(sub.materialName);
            p.nodeTransform = sub.nodeWorldTransform;
            asset.prims.push_back(std::move(p));
        }
        if (mn.x <= mx.x) {
            asset.bounds = {mn, mx};
        }
    }
    auto [insIt, unused] = prefabs_.emplace(key, std::move(asset));
    (void)unused;
    return insIt->second;
}

Matrix::Result<void> CityWorld::initialize(Matrix::Renderer3D& renderer,
                                           Matrix::Physics3D::IPhysicsWorld3D& physics,
                                           bool headlessFastMode) {
    materials_.clear();
    prefabs_.clear();
    chunks_.clear();
    traffic_.clear();
    streetLamps_.clear();
    districts_.clear();
    roadLines_.clear();
    checkpoints_.clear();
    smoke_.clear();
    totalMergedPieces_ = 0;

    locateAssetRoots();

    auto texOr = [&](Matrix::Result<Matrix::Texture2D> r, Matrix::Texture2D fallback) {
        return r ? r.value() : fallback;
    };
    texSmoke_ = texOr(renderer.loadTextureFromFile(
        externalRoot_ + "/VFX/brackeys_vfx_bundle/particles/alpha/circle_05_a.png",
        Matrix::RHI::FilterMode::Linear), renderer.whiteTexture());
    texBillboardHorizon_ = texOr(renderer.loadTextureFromFile("assets/world/billboard_horizon.png", Matrix::RHI::FilterMode::Linear), renderer.whiteTexture());
    texBillboardApex_ = texOr(renderer.loadTextureFromFile("assets/world/billboard_apex.png", Matrix::RHI::FilterMode::Linear), renderer.whiteTexture());

    {
        CityMaterialTemplate sm;
        sm.baseMaterial.albedoTexture = texSmoke_;
        sm.baseMaterial.albedoColor = Matrix::Color{0.86f, 0.88f, 0.92f, 0.42f};
        sm.baseMaterial.roughness = 0.95f;
        sm.baseMaterial.alphaBlend = true;
        sm.baseMaterial.doubleSided = true;
        sm.castShadows = false;
        matSmoke_ = internMaterial(sm);
    }
    {
        CityMaterialTemplate tail;
        tail.baseMaterial.albedoColor = Matrix::Color{0.2f, 0.02f, 0.02f, 1.0f};
        tail.baseMaterial.emissiveColor = Matrix::Color{1.0f, 0.08f, 0.04f, 1.0f};
        tail.baseMaterial.emissiveIntensity = 3.2f;
        tail.castShadows = false;
        matTailGlowRed_ = internMaterial(tail);
    }
    {
        CityMaterialTemplate rev;
        rev.baseMaterial.albedoColor = Matrix::Color{0.3f, 0.3f, 0.3f, 1.0f};
        rev.baseMaterial.emissiveColor = Matrix::Color{0.95f, 0.98f, 1.0f, 1.0f};
        rev.baseMaterial.emissiveIntensity = 2.8f;
        rev.castShadows = false;
        matReverseGlowWhite_ = internMaterial(rev);
    }
    {
        CityMaterialTemplate cp;
        cp.baseMaterial.albedoColor = Matrix::Color{0.15f, 0.85f, 1.0f, 0.28f};
        cp.baseMaterial.emissiveColor = Matrix::Color{0.12f, 0.85f, 1.0f, 1.0f};
        cp.baseMaterial.emissiveIntensity = 2.6f;
        cp.baseMaterial.alphaBlend = true;
        cp.baseMaterial.doubleSided = true;
        cp.castShadows = false;
        matCheckpointRing_ = internMaterial(cp);
    }

    auto planeRes = renderer.createMesh(Matrix::MeshBuilder::createPlane(1.0f, 1.0f, 1));
    if (planeRes) meshQuadPlane_ = planeRes.value();

    if (auto r = loadPlayableCars(renderer); !r) return r;
    if (auto r = loadTrafficCars(renderer); !r) return r;
    buildCityLayout(renderer, physics, headlessFastMode);
    spawnTrafficFleet(physics, headlessFastMode ? 8 : 28);

    return Matrix::Result<void>::ok();
}

Matrix::Result<void> CityWorld::loadPlayableCars(Matrix::Renderer3D& renderer) {
    const auto catalog = defaultVehicleCatalog();
    for (int ci = 0; ci < 5; ++ci) {
        auto& vis = playerCars_[static_cast<std::size_t>(ci)];
        vis = LoadedCarVisual{};
        const auto& spec = catalog[static_cast<std::size_t>(ci)];

        bool loadedExt = false;
        if (hasExternalAssets_) {
            const std::string extPath = externalRoot_ + "/3D/Cars/Models/" + spec.glbFile;
            auto glbRes = Matrix::MeshBuilder::loadGltfFile(extPath, false);
            if (glbRes) {
                loadedExt = true;
                // Identify the 4 wheel nodes to compute model center X & axle Z normalization
                std::vector<std::size_t> wheelIndices;
                for (std::size_t si = 0; si < glbRes.value().submeshes.size(); ++si) {
                    const std::string low = toLowerAscii(glbRes.value().submeshes[si].nodeName);
                    if (low.find("tire") != std::string::npos || low.find("wheel") != std::string::npos) {
                        wheelIndices.push_back(si);
                    }
                }
                float minX = 1e9f, maxX = -1e9f, minZ = 1e9f, maxZ = -1e9f;
                float rSum = 0.0f;
                int rCnt = 0;
                for (std::size_t wi : wheelIndices) {
                    const auto& sub = glbRes.value().submeshes[wi];
                    const Matrix::Vec3 t = extractTranslation(sub.nodeWorldTransform);
                    minX = std::min(minX, t.x);
                    maxX = std::max(maxX, t.x);
                    minZ = std::min(minZ, t.z);
                    maxZ = std::max(maxZ, t.z);
                    const float rx = (sub.geometry.bounds.max.x - sub.geometry.bounds.min.x) * 0.5f;
                    const float rz = (sub.geometry.bounds.max.z - sub.geometry.bounds.min.z) * 0.5f;
                    rSum += std::max(rx, rz);
                    ++rCnt;
                }
                const float extCenterX = wheelIndices.empty() ? 0.0f : (minX + maxX) * 0.5f;
                const float extCenterZ = wheelIndices.empty() ? 0.0f : (minZ + maxZ) * 0.5f;
                vis.centerOffsetX = extCenterX;
                if (rCnt > 0) vis.measuredWheelRadius = rSum / static_cast<float>(rCnt);

                for (auto& sub : glbRes.value().submeshes) {
                    // Explicitly inject Emissor.png from Textures/ if glTF already referenced or pair alongside
                    if (sub.emissiveTextureUri.empty() && sub.embeddedEmissiveTextureBytes.empty() &&
                        toLowerAscii(sub.materialName) != "mirror") {
                        sub.emissiveTextureUri = externalRoot_ + "/3D/Cars/Textures/" + spec.emissiveFile;
                        sub.emissiveFactor = Matrix::Color::white();
                    }
                    const std::string lowName = toLowerAscii(sub.nodeName);
                    const bool isWheel = (lowName.find("tire") != std::string::npos || lowName.find("wheel") != std::string::npos);
                    const std::uint32_t matId = registerMaterialFromSub(renderer, sub, false, !isWheel);

                    auto mRes = renderer.createMesh(sub.geometry);
                    if (!mRes) continue;
                    LoadedSubPart part{mRes.value(), matId, sub.nodeWorldTransform, sub.nodeName};

                    if (isWheel) {
                        const Matrix::Vec3 hub = extractTranslation(sub.nodeWorldTransform) - Matrix::Vec3{extCenterX, 0.0f, extCenterZ};
                        const int slot = (hub.z >= 0.0f) ? (hub.x < 0.0f ? 0 : 1) : (hub.x < 0.0f ? 2 : 3);
                        part.nodeTransform = stripTranslation(sub.nodeWorldTransform);
                        vis.wheelParts[static_cast<std::size_t>(slot)] = std::move(part);
                        vis.wheelValid[slot] = true;
                        vis.wheelHubs[static_cast<std::size_t>(slot)] = hub;
                    } else {
                        const Matrix::Vec3 nt = extractTranslation(sub.nodeWorldTransform) - Matrix::Vec3{extCenterX, 0.0f, extCenterZ};
                        part.nodeTransform.m[12] = nt.x;
                        part.nodeTransform.m[13] = nt.y;
                        part.nodeTransform.m[14] = nt.z;
                        vis.chassisParts.push_back(std::move(part));
                    }
                }
            }

            // Load corresponding detailed Interior cockpit GLB + animated steering wheel (flywheel_Car_X)
            const std::string intPath = externalRoot_ + "/3D/Cars/Models/" + spec.interiorGlbFile;
            auto intRes = Matrix::MeshBuilder::loadGltfFile(intPath, false);
            if (intRes) {
                float minX = 1e9f, maxX = -1e9f, minZ = 1e9f, maxZ = -1e9f;
                int wCnt = 0;
                for (const auto& sub : intRes.value().submeshes) {
                    const std::string low = toLowerAscii(sub.nodeName);
                    if (low.find("tire") != std::string::npos) {
                        const Matrix::Vec3 t = extractTranslation(sub.nodeWorldTransform);
                        minX = std::min(minX, t.x); maxX = std::max(maxX, t.x);
                        minZ = std::min(minZ, t.z); maxZ = std::max(maxZ, t.z);
                        ++wCnt;
                    }
                }
                const float intCenterX = (wCnt > 0) ? (minX + maxX) * 0.5f : 0.0f;
                const float intCenterZ = (wCnt > 0) ? (minZ + maxZ) * 0.5f : 0.0f;

                for (auto& sub : intRes.value().submeshes) {
                    const std::string lowName = toLowerAscii(sub.nodeName);
                    if (lowName.find("tire") != std::string::npos) {
                        continue; // Exterior wheels already animated dynamically!
                    }
                    const std::uint32_t matId = registerMaterialFromSub(renderer, sub, false, false);
                    auto mRes = renderer.createMesh(sub.geometry);
                    if (!mRes) continue;
                    LoadedSubPart part{mRes.value(), matId, sub.nodeWorldTransform, sub.nodeName};
                    const Matrix::Vec3 nt = extractTranslation(sub.nodeWorldTransform) - Matrix::Vec3{intCenterX, 0.0f, intCenterZ};
                    part.nodeTransform.m[12] = nt.x;
                    part.nodeTransform.m[13] = nt.y;
                    part.nodeTransform.m[14] = nt.z;

                    if (lowName.find("flywheel") != std::string::npos) {
                        vis.hasFlywheel = true;
                        vis.flywheelPivot = nt;
                        part.nodeTransform = stripTranslation(sub.nodeWorldTransform);
                        vis.flywheelPart = std::move(part);
                        // Position cockpit driver eye slightly behind & above steering wheel
                        vis.cockpitEyeLocal = {nt.x, nt.y + 0.24f, nt.z - 0.48f};
                    } else {
                        vis.interiorStaticParts.push_back(std::move(part));
                    }
                }
            }
        }

        if (!loadedExt) {
            // Fallback clean stylized silhouette when external assets missing
            CityMaterialTemplate bodyMat;
            bodyMat.baseMaterial.albedoColor = spec.uiAccent;
            bodyMat.baseMaterial.clearcoat = 0.92f;
            bodyMat.baseMaterial.roughness = 0.25f;
            const std::uint32_t mId = internMaterial(bodyMat);

            auto bodyData = Matrix::MeshBuilder::createCube(1.0f);
            auto bm = renderer.createMesh(bodyData);
            if (bm) {
                LoadedSubPart p{bm.value(), mId, Matrix::Math3D::trs({0, 0.58f, 0}, Matrix::Quat::identity(), {1.85f, 0.72f, 4.1f}), "chassis"};
                vis.chassisParts.push_back(std::move(p));
            }
            CityMaterialTemplate tireMat;
            tireMat.baseMaterial.albedoColor = Matrix::Color{0.10f, 0.10f, 0.12f, 1.0f};
            tireMat.baseMaterial.roughness = 0.85f;
            const std::uint32_t tmId = internMaterial(tireMat);
            auto wm = renderer.createMesh(Matrix::MeshBuilder::createCylinder(spec.wheelRadius, 0.25f, 16));
            const std::array<Matrix::Vec3, 4> fHubs{{
                {-spec.trackHalfWidth, spec.wheelRadius, spec.frontAxleZ},
                { spec.trackHalfWidth, spec.wheelRadius, spec.frontAxleZ},
                {-spec.trackHalfWidth, spec.wheelRadius, spec.rearAxleZ},
                { spec.trackHalfWidth, spec.wheelRadius, spec.rearAxleZ},
            }};
            for (int wi = 0; wi < 4; ++wi) {
                if (wm) {
                    vis.wheelParts[static_cast<std::size_t>(wi)] = {wm.value(), tmId, Matrix::Math3D::fromQuat(Matrix::Quat::fromAxisAngle({0,0,1}, kPi * 0.5f)), "wheel"};
                    vis.wheelValid[wi] = true;
                }
                vis.wheelHubs[static_cast<std::size_t>(wi)] = fHubs[static_cast<std::size_t>(wi)];
            }
        }
    }
    return Matrix::Result<void>::ok();
}

Matrix::Result<void> CityWorld::loadTrafficCars(Matrix::Renderer3D& renderer) {
    const std::array<const char*, 5> kkNames = {
        "car_sedan.gltf",
        "car_taxi.gltf",
        "car_police.gltf",
        "car_hatchback.gltf",
        "car_stationwagon.gltf",
    };
    const std::array<Matrix::Color, 5> fallbackColors = {
        Matrix::Color::fromRgba8(76, 128, 198),
        Matrix::Color::fromRgba8(242, 184, 42),
        Matrix::Color::fromRgba8(36, 48, 72),
        Matrix::Color::fromRgba8(192, 68, 68),
        Matrix::Color::fromRgba8(102, 142, 124),
    };

    for (int i = 0; i < 5; ++i) {
        bool loaded = false;
        if (hasExternalAssets_) {
            const std::string p = externalRoot_ + "/3D/KayKit_City_Builder_Bits_1.0_FREE/Assets/gltf/" + kkNames[static_cast<std::size_t>(i)];
            auto res = Matrix::MeshBuilder::loadGltfFile(p, false);
            if (res) {
                loaded = true;
                constexpr float kScale = 4.6f;
                for (auto& sub : res.value().submeshes) {
                    const std::uint32_t matId = registerMaterialFromSub(renderer, sub, false, true);
                    auto mRes = renderer.createMesh(sub.geometry);
                    if (!mRes) continue;
                    const std::string low = toLowerAscii(sub.nodeName);
                    if (low.find("wheel") != std::string::npos) {
                        const int slot = (low.find("front_left") != std::string::npos) ? 0
                                       : (low.find("front_right") != std::string::npos) ? 1
                                       : (low.find("rear_left") != std::string::npos) ? 2 : 3;
                        const Matrix::Vec3 hub = extractTranslation(sub.nodeWorldTransform) * kScale;
                        trafficWheelHubs_[static_cast<std::size_t>(i)][static_cast<std::size_t>(slot)] = hub;
                        trafficWheels_[static_cast<std::size_t>(i)][static_cast<std::size_t>(slot)] =
                            {mRes.value(), matId, Matrix::Math3D::scale({kScale, kScale, kScale}), sub.nodeName};
                    } else {
                        trafficChassis_[static_cast<std::size_t>(i)].push_back(
                            {mRes.value(), matId, Matrix::Math3D::scale({kScale, kScale, kScale}), sub.nodeName});
                    }
                }
            }
        }
        if (!loaded) {
            CityMaterialTemplate mt;
            mt.baseMaterial.albedoColor = fallbackColors[static_cast<std::size_t>(i)];
            mt.baseMaterial.clearcoat = 0.85f;
            mt.baseMaterial.roughness = 0.30f;
            const std::uint32_t mId = internMaterial(mt);
            auto bm = renderer.createMesh(Matrix::MeshBuilder::createCube(1.0f));
            if (bm) {
                trafficChassis_[static_cast<std::size_t>(i)].push_back(
                    {bm.value(), mId, Matrix::Math3D::trs({0, 0.5f, 0}, Matrix::Quat::identity(), {1.8f, 0.9f, 4.1f}), "traffic"});
            }
        }
    }
    return Matrix::Result<void>::ok();
}

void CityWorld::buildCityLayout(Matrix::Renderer3D& renderer,
                                Matrix::Physics3D::IPhysicsWorld3D& physics,
                                bool headlessFastMode) {
    // Accumulator keyed by (chunkX, chunkZ, matId, lodTier, splitIdx) at 90m block resolution for tight frustum & LOD culling
    struct BucketKey {
        std::int32_t cx = 0;
        std::int32_t cz = 0;
        std::uint32_t matId = 0;
        std::uint8_t lodTier = 0;
        std::uint32_t splitIdx = 0;
        bool operator==(const BucketKey& o) const noexcept {
            return cx == o.cx && cz == o.cz && matId == o.matId && lodTier == o.lodTier && splitIdx == o.splitIdx;
        }
    };
    struct BucketHash {
        std::size_t operator()(const BucketKey& k) const noexcept {
            std::size_t h = static_cast<std::size_t>(k.cx) * 73856093u;
            h ^= static_cast<std::size_t>(k.cz) * 19349663u;
            h ^= static_cast<std::size_t>(k.matId) * 83492791u;
            h ^= static_cast<std::size_t>(k.lodTier) * 15485863u;
            h ^= static_cast<std::size_t>(k.splitIdx) * 2971215073u;
            return h;
        }
    };

    std::unordered_map<BucketKey, Matrix::Mesh3DData, BucketHash> buckets;
    std::unordered_map<std::uint64_t, std::uint32_t> splitTracker;

    auto appendGeometry = [&](std::int32_t cx,
                              std::int32_t cz,
                              std::uint32_t matId,
                              const Matrix::Mesh3DData& srcGeo,
                              const Matrix::Mat4& worldMat,
                              std::uint8_t lodTier = 0) {
        const std::uint64_t baseTrack = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(cx)) << 44u) ^
                                        (static_cast<std::uint64_t>(static_cast<std::uint32_t>(cz)) << 26u) ^
                                        (static_cast<std::uint64_t>(lodTier) << 22u) ^
                                        static_cast<std::uint64_t>(matId);
        std::uint32_t splitIdx = splitTracker[baseTrack];
        BucketKey bk{cx, cz, matId, lodTier, splitIdx};
        auto& dst = buckets[bk];
        if (!dst.vertices.empty() && dst.vertices.size() + srcGeo.vertices.size() > 58000u) {
            ++splitIdx;
            splitTracker[baseTrack] = splitIdx;
            bk.splitIdx = splitIdx;
        }
        auto& target = buckets[bk];
        const std::uint32_t baseV = static_cast<std::uint32_t>(target.vertices.size());
        const Matrix::Mat4 normMat = invertNormal3x3(worldMat);

        target.vertices.reserve(baseV + srcGeo.vertices.size());
        for (const auto& v : srcGeo.vertices) {
            Matrix::Vertex3D tv = v;
            tv.position = Matrix::Math3D::transformPoint(worldMat, v.position);
            tv.normal = Matrix::Math3D::transformVector(normMat, v.normal).normalized({0.0f, 1.0f, 0.0f});
            tv.tangent = Matrix::Math3D::transformVector(worldMat, v.tangent).normalized({1.0f, 0.0f, 0.0f});
            target.vertices.push_back(tv);
        }
        target.indices.reserve(target.indices.size() + srcGeo.indices.size());
        for (std::uint32_t idx : srcGeo.indices) {
            target.indices.push_back(baseV + idx);
        }
        ++totalMergedPieces_;
    };

    auto placePrefab = [&](const PrefabAsset& asset,
                           Matrix::Vec3 pos,
                           float yawRad,
                           Matrix::Vec3 scl,
                           std::uint8_t lodTier = 0,
                           std::int32_t overrideCx = 9999,
                           std::int32_t overrideCz = 9999) {
        if (!asset.valid) return;
        const std::int32_t cx = (overrideCx != 9999) ? overrideCx : static_cast<std::int32_t>(std::floor(pos.x / kBlockStride));
        const std::int32_t cz = (overrideCz != 9999) ? overrideCz : static_cast<std::int32_t>(std::floor(pos.z / kBlockStride));
        const Matrix::Mat4 m = Matrix::Math3D::trs(pos, Matrix::Quat::fromAxisAngle({0, 1, 0}, yawRad), scl);
        for (const auto& pr : asset.prims) {
            appendGeometry(cx, cz, pr.materialId, pr.geometry, m, lodTier);
        }
    };

    auto addStaticBox = [&](Matrix::Vec3 center, Matrix::Vec3 halfExtents, float yawRad = 0.0f, float pitchRad = 0.0f, float friction = 0.7f) {
        Matrix::Physics3D::ColliderShape3D s;
        s.type = Matrix::Physics3D::ShapeType3D::Box;
        s.halfExtents = halfExtents;
        s.layer = kCityStaticLayer;
        s.material.friction = friction;
        s.material.restitution = 0.1f;

        Matrix::Physics3D::RigidBody3DDesc rb;
        rb.type = Matrix::Physics3D::BodyType3D::Static;
        rb.position = center;
        rb.rotation = Matrix::Quat::fromEulerRadians({pitchRad, yawRad, 0.0f});
        rb.shapes.push_back(s);
        (void)physics.createBody(rb);
    };

    // Deep bedrock slab underneath all city streets (top at y = -0.15, bottom at y = -50.15 so car center can never cross midpoint)
    addStaticBox({0.0f, kAsphaltY - 25.0f, 0.0f}, {1200.0f, 25.0f, 1200.0f}, 0.0f, 0.0f, 0.85f);

    const std::string dcBase = externalRoot_ + "/3D/Downtown City MegaKit/Exports/glTF (Godot)/";
    const std::string kkBase = externalRoot_ + "/3D/KayKit_City_Builder_Bits_1.0_FREE/Assets/gltf/";
    const std::string natBase = externalRoot_ + "/3D/Stylized Nature MegaKit/glTF/";

    const bool useFullGltf = hasExternalAssets_ && !headlessFastMode;
    PrefabAsset pStreet4, pInter4, pDcLarge, pDcMed, pDcSmall, pPlanter, pBollard;
    PrefabAsset pLamp, pTrafficL, pWaterTower, pBench;
    std::array<PrefabAsset, 8> pKkBuildings;
    std::array<PrefabAsset, 5> pTrees;
    std::array<PrefabAsset, 2> pPines;
    PrefabAsset pBush, pRock;

    if (useFullGltf) {
        pStreet4 = loadPrefab(renderer, "dc_street4", dcBase + "Street_4Lane.gltf", true);
        pInter4  = loadPrefab(renderer, "dc_inter4",  dcBase + "Street_4WayIntersection.gltf", true);
        pDcLarge = loadPrefab(renderer, "dc_bldL",    dcBase + "Building_Large_2.gltf", true);
        pDcMed   = loadPrefab(renderer, "dc_bldM",    dcBase + "Building_Medium_2_001.gltf", true);
        pDcSmall = loadPrefab(renderer, "dc_bldS",    dcBase + "Building_Small_1.gltf", true);
        pPlanter = loadPrefab(renderer, "dc_planter", dcBase + "Prop_Planter_Single.gltf", true);
        pBollard = loadPrefab(renderer, "dc_bollard", dcBase + "Prop_Bollard.gltf", true);
        pLamp    = loadPrefab(renderer, "kk_lamp",    kkBase + "streetlight.gltf", true);
        pTrafficL = loadPrefab(renderer, "kk_tl",     kkBase + "trafficlight_A.gltf", true);
        pWaterTower = loadPrefab(renderer, "kk_wt",   kkBase + "watertower.gltf", true);
        pBench   = loadPrefab(renderer, "kk_bench",   kkBase + "bench.gltf", true);
        const char kkLetters[8] = {'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H'};
        for (int bi = 0; bi < 8; ++bi) {
            const std::string bn = std::string("building_") + kkLetters[bi] + ".gltf";
            pKkBuildings[static_cast<std::size_t>(bi)] = loadPrefab(renderer, "kk_b" + std::to_string(bi), kkBase + bn, true);
        }
        for (int ti = 0; ti < 5; ++ti) {
            // Use the lighter CommonTree_3/5 variants across park and street medians for consistent frame pacing
            const int mappedIdx = (ti % 2 == 0) ? 5 : 3;
            const std::string tn = "CommonTree_" + std::to_string(mappedIdx) + ".gltf";
            pTrees[static_cast<std::size_t>(ti)] = loadPrefab(renderer, "nat_t" + std::to_string(ti), natBase + tn, true, true);
        }
        pPines[0] = loadPrefab(renderer, "nat_p5", natBase + "Pine_5.gltf", true, true);
        pPines[1] = loadPrefab(renderer, "nat_p4", natBase + "Pine_4.gltf", true, true);
        pBush = loadPrefab(renderer, "nat_bush", natBase + "Bush_Common.gltf", true, true);
        pRock = loadPrefab(renderer, "nat_rock", natBase + "Rock_Medium_1.gltf", true, false);
    }

    // Create procedural material templates for sidewalks, turf, asphalt fallback, lamps, water, bridges, billboards
    auto makeSolidMat = [&](Matrix::Color albedo, float rough, float metal = 0.0f, Matrix::MaterialShadingMode mode = Matrix::MaterialShadingMode::StandardPBR,
                            Matrix::Texture2D tex = {}, Matrix::Texture2D norm = {}, Matrix::Texture2D orm = {}, bool castShadows = true,
                            Matrix::Color em = Matrix::Color::black(), float emInt = 0.0f, float uvScale = 1.0f) {
        CityMaterialTemplate mt;
        mt.baseMaterial.albedoColor = albedo;
        mt.baseMaterial.roughness = rough;
        mt.baseMaterial.metallic = metal;
        mt.baseMaterial.shadingMode = mode;
        mt.baseMaterial.albedoTexture = tex;
        mt.baseMaterial.normalTexture = norm;
        mt.baseMaterial.metallicRoughnessTexture = orm;
        mt.baseMaterial.sampleOcclusionFromOrmR = orm.isValid();
        mt.baseMaterial.emissiveColor = em;
        mt.baseMaterial.emissiveIntensity = emInt;
        mt.baseMaterial.uvScale = uvScale;
        mt.castShadows = castShadows;
        return internMaterial(mt);
    };

    const std::string dcTexDir = externalRoot_ + "/3D/Downtown City MegaKit/Textures/";
    const auto texConcrete = hasExternalAssets_ ? loadCachedTexture(renderer, dcTexDir + "T_Concrete_BaseColor.png", {}) : Matrix::Texture2D{};
    const auto texConcreteNorm = hasExternalAssets_ ? loadCachedTexture(renderer, dcTexDir + "T_Concrete_Normal.png", {}) : Matrix::Texture2D{};
    const auto texConcreteOrm = hasExternalAssets_ ? loadCachedTexture(renderer, dcTexDir + "T_Concrete_ORM.png", {}) : Matrix::Texture2D{};
    const auto texAsphalt = hasExternalAssets_ ? loadCachedTexture(renderer, dcTexDir + "T_Concrete_Asphalt_BaseColor.png", {}) : Matrix::Texture2D{};
    const auto texAsphaltNorm = texConcreteNorm;
    const auto texAsphaltOrm = texConcreteOrm;
    const auto texGrass = hasExternalAssets_ ? loadCachedTexture(renderer, externalRoot_ + "/3D/Stylized Nature MegaKit/glTF/Grass.png", {}) : Matrix::Texture2D{};

    const std::uint32_t matSidewalkDeck = makeSolidMat(Matrix::Color::fromRgba8(178, 180, 184), 0.84f, 0.02f, Matrix::MaterialShadingMode::StandardPBR, texConcrete, texConcreteNorm, texConcreteOrm, false, Matrix::Color::black(), 0.0f, 14.0f);
    const std::uint32_t matAsphaltRoad  = makeSolidMat(Matrix::Color::fromRgba8(180, 185, 195), 0.74f, 0.02f, Matrix::MaterialShadingMode::StandardPBR, texAsphalt, texAsphaltNorm, texAsphaltOrm, false, Matrix::Color::black(), 0.0f, 12.0f);
    const std::uint32_t matParkTurf     = makeSolidMat(Matrix::Color::fromRgba8(72, 138, 62),   0.92f, 0.00f, Matrix::MaterialShadingMode::StandardPBR, texGrass, {}, {}, false, Matrix::Color::black(), 0.0f, 16.0f);
    const std::uint32_t matWaterBay     = makeSolidMat(Matrix::Color::fromRgba8(24, 96, 146),   0.10f, 0.15f, Matrix::MaterialShadingMode::Water, {}, {}, {}, false);

    CityMaterialTemplate lampBulbTmpl;
    lampBulbTmpl.baseMaterial.albedoColor = Matrix::Color::fromRgba8(255, 224, 168);
    lampBulbTmpl.baseMaterial.emissiveColor = Matrix::Color::fromRgba8(255, 206, 135);
    lampBulbTmpl.baseMaterial.emissiveIntensity = 2.8f;
    lampBulbTmpl.lampBulbGlow = true;
    lampBulbTmpl.castShadows = false;
    const std::uint32_t matLampBulb = internMaterial(lampBulbTmpl);

    CityMaterialTemplate bbHorizonTmpl;
    bbHorizonTmpl.baseMaterial.albedoTexture = texBillboardHorizon_;
    bbHorizonTmpl.baseMaterial.emissiveTexture = texBillboardHorizon_;
    bbHorizonTmpl.baseMaterial.emissiveColor = Matrix::Color::white();
    bbHorizonTmpl.baseMaterial.emissiveIntensity = 1.15f;
    bbHorizonTmpl.billboardGlow = true;
    const std::uint32_t matBillboardHorizon = internMaterial(bbHorizonTmpl);

    CityMaterialTemplate bbApexTmpl;
    bbApexTmpl.baseMaterial.albedoTexture = texBillboardApex_;
    bbApexTmpl.baseMaterial.emissiveTexture = texBillboardApex_;
    bbApexTmpl.baseMaterial.emissiveColor = Matrix::Color::white();
    bbApexTmpl.baseMaterial.emissiveIntensity = 1.15f;
    bbApexTmpl.billboardGlow = true;
    const std::uint32_t matBillboardApex = internMaterial(bbApexTmpl);

    const Matrix::Mesh3DData unitCube = Matrix::MeshBuilder::createCube(1.0f);
    const Matrix::Mesh3DData unitPlane = Matrix::MeshBuilder::createPlane(1.0f, 1.0f, 1);

    // Build road intersections & connecting 4-lane boulevards across the 13x13 grid ([-540m..+540m])
    for (int iz = kGridMin; iz <= kGridMax; ++iz) {
        const float z = static_cast<float>(iz) * kBlockStride;
        roadLines_.push_back({static_cast<float>(kGridMin) * kBlockStride, z,
                              static_cast<float>(kGridMax) * kBlockStride, z, 6.5f});
        for (int ix = kGridMin; ix <= kGridMax; ++ix) {
            const float x = static_cast<float>(ix) * kBlockStride;
            if (iz == kGridMin) {
                roadLines_.push_back({x, static_cast<float>(kGridMin) * kBlockStride,
                                      x, static_cast<float>(kGridMax) * kBlockStride, 6.5f});
            }

            // Intersection centerpiece
            if (pInter4.valid) {
                placePrefab(pInter4, {x, 0.0f, z}, 0.0f, {1.0f, 1.0f, 1.0f});
            } else {
                appendGeometry(ix, iz, matAsphaltRoad, unitPlane,
                               Matrix::Math3D::trs({x, kAsphaltY, z}, Matrix::Quat::identity(), {18.0f, 1.0f, 18.0f}));
            }

            // Streetlamp poles on alternating corners (glows warmly at Dusk/Night)
            const std::array<Matrix::Vec3, 2> corners = {{{x + 9.2f, 0.0f, z + 9.2f}, {x - 9.2f, 0.0f, z - 9.2f}}};
            for (int ci = 0; ci < 2; ++ci) {
                if ((std::abs(ix + iz + ci) % 2) != 0) continue;
                const Matrix::Vec3 lp = corners[static_cast<std::size_t>(ci)];
                const float lYaw = (ci == 0) ? (kPi * 1.25f) : (kPi * 0.25f);
                if (pLamp.valid) {
                    placePrefab(pLamp, lp, lYaw, {6.0f, 6.0f, 6.0f});
                } else {
                    appendGeometry(ix, iz, matSidewalkDeck, unitCube,
                                   Matrix::Math3D::trs({lp.x, 2.8f, lp.z}, Matrix::Quat::identity(), {0.2f, 5.6f, 0.2f}));
                }
                const Matrix::Vec3 bulbPos{lp.x + std::sin(lYaw) * 0.9f, 5.5f, lp.z + std::cos(lYaw) * 0.9f};
                appendGeometry(ix, iz, matLampBulb, unitCube,
                               Matrix::Math3D::trs(bulbPos, Matrix::Quat::identity(), {0.42f, 0.18f, 0.42f}));
                streetLamps_.push_back({bulbPos - Matrix::Vec3{0.0f, 0.35f, 0.0f}, Matrix::Color::fromRgba8(255, 206, 136), 18.0f, 28.0f});
            }

            // Connect East (ix -> ix + 1): 12 x 6m segments spanning [+9..+81]
            if (ix < kGridMax) {
                for (int seg = 0; seg < 12; ++seg) {
                    const float sx = x + 12.0f + static_cast<float>(seg) * 6.0f;
                    if (pStreet4.valid) {
                        placePrefab(pStreet4, {sx, 0.0f, z}, 0.0f, {1.0f, 1.0f, 1.0f});
                    } else {
                        appendGeometry(ix, iz, matAsphaltRoad, unitPlane,
                                       Matrix::Math3D::trs({sx, kAsphaltY, z}, Matrix::Quat::identity(), {6.0f, 1.0f, 12.0f}));
                    }
                }
            }
            // Connect South (iz -> iz + 1): rotated 90 degrees around Y
            if (iz < kGridMax) {
                for (int seg = 0; seg < 12; ++seg) {
                    const float sz = z + 12.0f + static_cast<float>(seg) * 6.0f;
                    if (pStreet4.valid) {
                        placePrefab(pStreet4, {x, 0.0f, sz}, kPi * 0.5f, {1.0f, 1.0f, 1.0f});
                    } else {
                        appendGeometry(ix, iz, matAsphaltRoad, unitPlane,
                                       Matrix::Math3D::trs({x, kAsphaltY, sz}, Matrix::Quat::identity(), {12.0f, 1.0f, 6.0f}));
                    }
                }
            }
        }
    }

    // Distant Downtown skyline proxy material (warm dark brick/concrete + subtle night window glow)
    const auto texRedBrick = hasExternalAssets_ ? loadCachedTexture(renderer, dcTexDir + "T_RedBrick_BaseColor.png", {}) : Matrix::Texture2D{};
    const auto texLitWindow = hasExternalAssets_ ? loadCachedTexture(renderer, dcTexDir + "T_lit_interior_1.png", {}) : Matrix::Texture2D{};
    const auto matSkylineTower = makeSolidMat(Matrix::Color::fromRgba8(74, 58, 52), 0.78f, 0.05f, Matrix::MaterialShadingMode::StandardPBR,
                                              texRedBrick.isValid() ? texRedBrick : texConcrete, texConcreteNorm, texConcreteOrm, false,
                                              Matrix::Color::black(), 0.0f, 3.5f);
    std::uint32_t matSkylineLit = matSkylineTower;
    {
        CityMaterialTemplate skyLit;
        skyLit.baseMaterial.albedoColor = Matrix::Color::fromRgba8(72, 56, 50);
        skyLit.baseMaterial.albedoTexture = texRedBrick.isValid() ? texRedBrick : texConcrete;
        skyLit.baseMaterial.normalTexture = texConcreteNorm;
        skyLit.baseMaterial.metallicRoughnessTexture = texConcreteOrm;
        skyLit.baseMaterial.emissiveTexture = texLitWindow;
        skyLit.baseMaterial.emissiveColor = Matrix::Color::fromRgba8(255, 204, 140);
        skyLit.baseMaterial.emissiveIntensity = 0.25f;
        skyLit.baseMaterial.roughness = 0.76f;
        skyLit.baseMaterial.metallic = 0.04f;
        skyLit.baseMaterial.uvScale = 3.5f;
        skyLit.litInteriorNightGlow = true;
        skyLit.castShadows = false;
        matSkylineLit = internMaterial(skyLit);
    }

    // Build inner 72m x 72m city blocks & districts!
    const std::uint32_t matFallbackSky = makeSolidMat(Matrix::Color::fromRgba8(58, 72, 92), 0.42f, 0.2f);
    for (int iz = kGridMin; iz < kGridMax; ++iz) {
        for (int ix = kGridMin; ix < kGridMax; ++ix) {
            const float bx = (static_cast<float>(ix) + 0.5f) * kBlockStride;
            const float bz = (static_cast<float>(iz) + 0.5f) * kBlockStride;

            DistrictKind kind = DistrictKind::Midtown;
            if (std::abs(ix) <= 1 && std::abs(iz) <= 1) {
                kind = DistrictKind::DowntownCore;
            } else if ((ix == 2 || ix == 3) && (iz >= -1 && iz <= 1)) {
                kind = DistrictKind::CentralPark;
            } else if (ix >= 4) {
                kind = DistrictKind::HarborDistrict;
            }
            districts_.push_back({bx - 36.0f, bz - 36.0f, bx + 36.0f, bz + 36.0f, kind});

            // Block ground pad at y = 0.0 visual, and smooth 7cm forgiving curb collider so curbs don't punt tires!
            const std::uint32_t groundMat = (kind == DistrictKind::CentralPark) ? matParkTurf : matSidewalkDeck;
            appendGeometry(ix, iz, groundMat, unitCube,
                           Matrix::Math3D::trs({bx, -0.075f, bz}, Matrix::Quat::identity(), {72.0f, 0.15f, 72.0f}), 0);
            addStaticBox({bx, -0.105f, bz}, {36.0f, 0.045f, 36.0f}, 0.0f, 0.0f,
                         (kind == DistrictKind::CentralPark) ? 0.55f : 0.78f);

            // Leave a couple plazas / expressway bridge clear along Z=0 / X=-90..+90
            if (kind == DistrictKind::CentralPark) {
                // Lush park trees (LOD tier 1 close detail), boulders & bushes!
                const int treeCount = headlessFastMode ? 4 : 12;
                for (int t = 0; t < treeCount; ++t) {
                    const std::uint32_t h = hashDeterministic(ix, iz, t * 17 + 5);
                    const float ox = -28.0f + static_cast<float>(h % 56u);
                    const float oz = -28.0f + static_cast<float>((h >> 8u) % 56u);
                    const float yaw = static_cast<float>((h >> 16u) % 360u) * (kPi / 180.0f);
                    const float sc = 1.05f + static_cast<float>(h % 7u) * 0.12f;
                    const auto& treePrefab = (t % 2 == 0) ? pPines[h % 2u] : pTrees[h % 5u];
                    if (treePrefab.valid) {
                        placePrefab(treePrefab, {bx + ox, 0.0f, bz + oz}, yaw, {sc, sc, sc}, 1, ix, iz);
                    } else {
                        appendGeometry(ix, iz, matParkTurf, unitCube,
                                       Matrix::Math3D::trs({bx + ox, 3.2f, bz + oz}, Matrix::Quat::identity(), {2.2f, 6.4f, 2.2f}), 1);
                    }
                    addStaticBox({bx + ox, 1.5f, bz + oz}, {0.50f, 1.5f, 0.50f}, 0.0f, 0.0f, 0.04f);
                }
                if (pBush.valid && !headlessFastMode) {
                    for (int bi = 0; bi < 6; ++bi) {
                        const std::uint32_t h = hashDeterministic(ix + 11, iz - 7, bi);
                        const float ox = -30.0f + static_cast<float>(h % 60u);
                        const float oz = -30.0f + static_cast<float>((h >> 8u) % 60u);
                        placePrefab(pBush, {bx + ox, 0.0f, bz + oz}, 0.0f, {1.4f, 1.4f, 1.4f}, 1, ix, iz);
                    }
                }
                if (pRock.valid && !headlessFastMode) {
                    placePrefab(pRock, {bx + 8.0f, 0.0f, bz - 6.0f}, 0.4f, {1.6f, 1.6f, 1.6f}, 0, ix, iz);
                    addStaticBox({bx + 8.0f, 1.2f, bz - 6.0f}, {1.8f, 1.2f, 1.8f}, 0.0f, 0.0f, 0.04f);
                }
            } else if (kind == DistrictKind::DowntownCore) {
                // Towering Financial Core: detailed hero geometry <= 195m (LOD 1), light stepped tower silhouette > 195m (LOD 2)
                auto placeCenteredBuilding = [&](const PrefabAsset& pf, Matrix::Vec3 desiredCenter, float yaw, Matrix::Vec3 scl) {
                    const Matrix::Vec3 localMid{
                        (pf.bounds.min.x + pf.bounds.max.x) * 0.5f * scl.x,
                        pf.bounds.min.y * scl.y,
                        (pf.bounds.min.z + pf.bounds.max.z) * 0.5f * scl.z,
                    };
                    const Matrix::Vec3 rotatedOffset = Matrix::Quat::fromAxisAngle({0, 1, 0}, yaw).rotate(localMid);
                    placePrefab(pf, desiredCenter - rotatedOffset, yaw, scl, 1, ix, iz);
                    const Matrix::Vec3 halfLocal{
                        (pf.bounds.max.x - pf.bounds.min.x) * 0.5f * scl.x,
                        (pf.bounds.max.y - pf.bounds.min.y) * 0.5f * scl.y,
                        (pf.bounds.max.z - pf.bounds.min.z) * 0.5f * scl.z,
                    };
                    addStaticBox({desiredCenter.x, desiredCenter.y + halfLocal.y - 1.5f, desiredCenter.z},
                                 {halfLocal.x, halfLocal.y + 1.5f, halfLocal.z}, yaw, 0.0f, 0.02f);

                    // Lightweight 2-tier skyline proxy for > 195m view distances
                    const float baseW = std::max(10.0f, halfLocal.x * 1.9f);
                    const float baseD = std::max(10.0f, halfLocal.z * 1.9f);
                    const float totH = std::max(18.0f, halfLocal.y * 2.0f);
                    appendGeometry(ix, iz, matSkylineLit, unitCube,
                                   Matrix::Math3D::trs({desiredCenter.x, totH * 0.38f, desiredCenter.z},
                                                       Matrix::Quat::fromAxisAngle({0, 1, 0}, yaw), {baseW, totH * 0.76f, baseD}), 2);
                    appendGeometry(ix, iz, matSkylineTower, unitCube,
                                   Matrix::Math3D::trs({desiredCenter.x, totH * 0.88f, desiredCenter.z},
                                                       Matrix::Quat::fromAxisAngle({0, 1, 0}, yaw), {baseW * 0.72f, totH * 0.24f, baseD * 0.72f}), 2);
                };

                const std::array<Matrix::Vec3, 4> quads{{{bx - 16.5f, 0.0f, bz - 16.5f},
                                                         {bx + 16.5f, 0.0f, bz - 16.5f},
                                                         {bx - 16.5f, 0.0f, bz + 16.5f},
                                                         {bx + 16.5f, 0.0f, bz + 16.5f}}};
                for (int q = 0; q < 4; ++q) {
                    const std::uint32_t h = hashDeterministic(ix, iz, q + 31);
                    const float yaw = static_cast<float>(q) * (kPi * 0.5f);
                    const float heightMul = 1.0f + static_cast<float>(h % 4u) * 0.42f;
                    if (pDcLarge.valid && (q % 2 == 0)) {
                        placeCenteredBuilding(pDcLarge, quads[static_cast<std::size_t>(q)], yaw, {1.05f, heightMul, 1.05f});
                    } else if (pDcMed.valid) {
                        placeCenteredBuilding(pDcMed, quads[static_cast<std::size_t>(q)], yaw, {1.25f, heightMul, 1.25f});
                    } else {
                        const float bH = 26.0f * heightMul;
                        appendGeometry(ix, iz, matFallbackSky, unitCube,
                                       Matrix::Math3D::trs({quads[static_cast<std::size_t>(q)].x, bH * 0.5f, quads[static_cast<std::size_t>(q)].z},
                                                           Matrix::Quat::identity(), {22.0f, bH, 22.0f}), 0);
                        addStaticBox({quads[static_cast<std::size_t>(q)].x, bH * 0.5f - 1.5f, quads[static_cast<std::size_t>(q)].z},
                                     {11.0f, bH * 0.5f + 1.5f, 11.0f}, 0.0f, 0.0f, 0.02f);
                    }

                    // Emissive AssetEngine billboards on avenue corners!
                    if (q == 0 && (std::abs(ix + iz) % 2 == 0)) {
                        const std::uint32_t bbMat = ((ix + iz) % 4 == 0) ? matBillboardHorizon : matBillboardApex;
                        const Matrix::Vec3 bbPos{bx, 11.5f, bz - 31.0f};
                        appendGeometry(ix, iz, bbMat, unitCube,
                                       Matrix::Math3D::trs(bbPos, Matrix::Quat::identity(), {14.0f, 7.0f, 0.6f}), 0);
                    }
                }
            } else {
                // Midtown & Harbor commercial blocks using crisp low-poly KayKit City Builder buildings (~1.4k tris)
                auto placeCenteredMid = [&](const PrefabAsset& pf, Matrix::Vec3 desiredCenter, float yaw, Matrix::Vec3 scl) {
                    const Matrix::Vec3 localMid{
                        (pf.bounds.min.x + pf.bounds.max.x) * 0.5f * scl.x,
                        pf.bounds.min.y * scl.y,
                        (pf.bounds.min.z + pf.bounds.max.z) * 0.5f * scl.z,
                    };
                    const Matrix::Vec3 rotatedOffset = Matrix::Quat::fromAxisAngle({0, 1, 0}, yaw).rotate(localMid);
                    placePrefab(pf, desiredCenter - rotatedOffset, yaw, scl, 0, ix, iz);
                    const Matrix::Vec3 halfLocal{
                        (pf.bounds.max.x - pf.bounds.min.x) * 0.5f * scl.x,
                        (pf.bounds.max.y - pf.bounds.min.y) * 0.5f * scl.y,
                        (pf.bounds.max.z - pf.bounds.min.z) * 0.5f * scl.z,
                    };
                    addStaticBox({desiredCenter.x, desiredCenter.y + halfLocal.y - 1.5f, desiredCenter.z},
                                 {halfLocal.x, halfLocal.y + 1.5f, halfLocal.z}, yaw, 0.0f, 0.02f);
                };

                const std::array<Matrix::Vec3, 4> quads{{{bx - 16.5f, 0.0f, bz - 16.5f},
                                                         {bx + 16.5f, 0.0f, bz - 16.5f},
                                                         {bx - 16.5f, 0.0f, bz + 16.5f},
                                                         {bx + 16.5f, 0.0f, bz + 16.5f}}};
                for (int q = 0; q < 4; ++q) {
                    const std::uint32_t h = hashDeterministic(ix, iz, q * 13 + 7);
                    const float yaw = static_cast<float>(h % 4u) * (kPi * 0.5f);
                    const auto& kkB = pKkBuildings[h % 8u];
                    if (kkB.valid) {
                        const float kScale = 6.2f + static_cast<float>(h % 3u) * 0.9f;
                        placeCenteredMid(kkB, quads[static_cast<std::size_t>(q)], yaw, {kScale, kScale * (0.9f + 0.25f * (h % 3u)), kScale});
                    } else {
                        const float bH = 14.0f + static_cast<float>((h % 4u) * 6u);
                        appendGeometry(ix, iz, matFallbackSky, unitCube,
                                       Matrix::Math3D::trs({quads[static_cast<std::size_t>(q)].x, bH * 0.5f, quads[static_cast<std::size_t>(q)].z},
                                                           Matrix::Quat::identity(), {14.0f, bH, 14.0f}), 0);
                        addStaticBox({quads[static_cast<std::size_t>(q)].x, bH * 0.5f - 1.5f, quads[static_cast<std::size_t>(q)].z},
                                     {7.0f, bH * 0.5f + 1.5f, 7.0f}, 0.0f, 0.0f, 0.02f);
                    }
                }
                if (pTrees[0].valid && !headlessFastMode && ((ix + iz) % 2 == 0)) {
                    placePrefab(pTrees[(ix + iz) & 3], {bx, 0.0f, bz}, 0.0f, {1.1f, 1.1f, 1.1f}, 1, ix, iz);
                }
            }
        }
    }

    // Coastal Harbor Canal / Ocean Vista on the East side + Drivable Express Overpass Skybridge on West Boulevard!
    {
        const float harborX = static_cast<float>(kGridMax) * kBlockStride + 160.0f;
        appendGeometry(10, 0, matWaterBay, unitPlane,
                       Matrix::Math3D::trs({harborX, -0.8f, 0.0f}, Matrix::Quat::identity(), {320.0f, 1.0f, 1600.0f}));

        // Drivable elevated Overpass Bridge on X = 0 avenue southbound segment z in [205..335] (test suspension & elevation!)
        constexpr float bridgeCenterX = 0.0f;
        constexpr float bridgeDeckY = 4.2f;
        constexpr float rampHalfLenZ = 24.0f;
        constexpr float deckHalfLenZ = 24.0f;
        const float slopePitch = std::atan2(bridgeDeckY + 0.15f, rampHalfLenZ * 2.0f);

        // North ramp ascending (+Z) centered at z = 212
        const Matrix::Mat4 rampUpMat = Matrix::Math3D::trs(
            {bridgeCenterX, bridgeDeckY * 0.5f - 0.12f, 212.0f},
            Matrix::Quat::fromEulerRadians({-slopePitch, 0.0f, 0.0f}),
            {11.0f, 0.4f, rampHalfLenZ * 2.0f});
        appendGeometry(0, 2, matAsphaltRoad, unitCube, rampUpMat);
        addStaticBox({bridgeCenterX, bridgeDeckY * 0.5f - 0.12f, 212.0f}, {5.5f, 0.2f, rampHalfLenZ}, 0.0f, -slopePitch, 0.85f);

        // Flat Overpass Center Span at z = 260
        const Matrix::Mat4 topDeckMat = Matrix::Math3D::trs(
            {bridgeCenterX, bridgeDeckY - 0.2f, 260.0f},
            Matrix::Quat::identity(),
            {11.0f, 0.4f, deckHalfLenZ * 2.0f});
        appendGeometry(0, 2, matAsphaltRoad, unitCube, topDeckMat);
        addStaticBox({bridgeCenterX, bridgeDeckY - 0.2f, 260.0f}, {5.5f, 0.2f, deckHalfLenZ}, 0.0f, 0.0f, 0.85f);

        // South ramp descending (+Z) centered at z = 308
        const Matrix::Mat4 rampDnMat = Matrix::Math3D::trs(
            {bridgeCenterX, bridgeDeckY * 0.5f - 0.12f, 308.0f},
            Matrix::Quat::fromEulerRadians({slopePitch, 0.0f, 0.0f}),
            {11.0f, 0.4f, rampHalfLenZ * 2.0f});
        appendGeometry(0, 3, matAsphaltRoad, unitCube, rampDnMat);
        addStaticBox({bridgeCenterX, bridgeDeckY * 0.5f - 0.12f, 308.0f}, {5.5f, 0.2f, rampHalfLenZ}, 0.0f, slopePitch, 0.85f);

        // Guard rails / glowing overpass banner
        appendGeometry(0, 2, matBillboardHorizon, unitCube,
                       Matrix::Math3D::trs({bridgeCenterX, bridgeDeckY + 4.8f, 260.0f}, Matrix::Quat::identity(), {13.0f, 3.4f, 0.5f}));
    }

    // Perimeter safety boundary walls outside express ring road (+/- 575m)
    const float boundD = static_cast<float>(kGridMax) * kBlockStride + 30.0f;
    addStaticBox({0.0f, 2.0f, -boundD}, {boundD, 4.0f, 3.0f});
    addStaticBox({0.0f, 2.0f,  boundD}, {boundD, 4.0f, 3.0f});
    addStaticBox({-boundD, 2.0f, 0.0f}, {3.0f, 4.0f, boundD});
    addStaticBox({ boundD, 2.0f, 0.0f}, {3.0f, 4.0f, boundD});

    // Checkpoint sprint loop circling Downtown -> Central Park -> Harbor Blvd -> Overpass!
    checkpoints_ = {
        {  0.0f, 0.0f, 180.0f},
        {  0.0f, 4.4f, 260.0f}, // Overpass Apex!
        {180.0f, 0.0f, 270.0f},
        {360.0f, 0.0f, 180.0f}, // Central Park Edge
        {360.0f, 0.0f, -90.0f},
        {180.0f, 0.0f, -180.0f},
        {-90.0f, 0.0f, -180.0f},
        {-180.0f, 0.0f,   0.0f},
    };

    // Finalize merged GPU chunk meshes!
    chunks_.reserve(buckets.size());
    for (auto& [key, geo] : buckets) {
        if (geo.vertices.empty() || geo.indices.size() < 3u) continue;
        geo.recomputeBounds();
        auto mRes = renderer.createMesh(geo);
        if (!mRes) continue;
        CityChunkBatch batch;
        batch.mesh = mRes.value();
        batch.materialId = key.matId;
        batch.bounds = geo.bounds;
        batch.lodAnchorX = (static_cast<float>(key.cx) + 0.5f) * kBlockStride;
        batch.lodAnchorZ = (static_cast<float>(key.cz) + 0.5f) * kBlockStride;
        batch.lodTier = key.lodTier;
        batch.castShadows = materials_[key.matId].castShadows && (key.lodTier != 2);
        chunks_.push_back(std::move(batch));
    }
}

void CityWorld::spawnTrafficFleet(Matrix::Physics3D::IPhysicsWorld3D& physics, int count) {
    traffic_.clear();
    for (int i = 0; i < count; ++i) {
        TrafficVehicle tv;
        tv.modelVariant = i % 5;
        tv.axisMode = i % 2; // alternate N-S and E-W avenues
        const int avenueIdx = kGridMin + ((i / 2) * 2) % (kGridMax - kGridMin + 1);
        const bool positiveDir = ((i / 2) % 2) == 0;
        tv.dirSign = positiveDir ? 1.0f : -1.0f;
        // Right-hand lane offset (~3.2m right of centerline)
        const float laneOffset = positiveDir ? -3.1f : 3.1f;
        tv.laneCoord = static_cast<float>(avenueIdx) * kBlockStride + laneOffset;
        tv.travelCoord = -420.0f + static_cast<float>((i * 73) % 840);
        tv.targetSpeedMps = 11.5f + static_cast<float>(i % 5) * 1.8f;
        tv.speedMps = tv.targetSpeedMps;
        tv.position = (tv.axisMode == 0)
                          ? Matrix::Vec3{tv.laneCoord, kAsphaltY + 0.28f, tv.travelCoord}
                          : Matrix::Vec3{tv.travelCoord, kAsphaltY + 0.28f, tv.laneCoord};
        tv.prevPosition = tv.position;
        tv.yawRadians = (tv.axisMode == 0)
                            ? (tv.dirSign > 0 ? 0.0f : kPi)
                            : (tv.dirSign > 0 ? kPi * 0.5f : -kPi * 0.5f);
        tv.prevYawRadians = tv.yawRadians;

        Matrix::Physics3D::ColliderShape3D cs;
        cs.type = Matrix::Physics3D::ShapeType3D::Box;
        cs.offset = {0.0f, 0.55f, 0.0f};
        cs.halfExtents = {0.95f, 0.58f, 2.15f};
        cs.layer = kTrafficLayer;
        cs.material.friction = 0.5f;

        Matrix::Physics3D::RigidBody3DDesc rb;
        rb.type = Matrix::Physics3D::BodyType3D::Kinematic;
        rb.position = tv.position;
        rb.rotation = Matrix::Quat::fromAxisAngle({0.0f, 1.0f, 0.0f}, tv.yawRadians);
        rb.shapes.push_back(cs);
        tv.collider = physics.createBody(rb);
        traffic_.push_back(tv);
    }
}

void CityWorld::updateTraffic(Matrix::Physics3D::IPhysicsWorld3D& physics,
                              Matrix::Vec3 playerPos,
                              float dt) {
    if (dt <= 0.0f) return;
    const float limitMin = static_cast<float>(kGridMin) * kBlockStride + 10.0f;
    const float limitMax = static_cast<float>(kGridMax) * kBlockStride - 10.0f;

    for (std::size_t i = 0; i < traffic_.size(); ++i) {
        auto& tv = traffic_[i];
        tv.prevPosition = tv.position;
        tv.prevYawRadians = tv.yawRadians;
        tv.prevWheelSpin = tv.wheelSpin;
        float desired = tv.targetSpeedMps;

        // Yield smoothly if approaching player vehicle ahead in same lane
        const Matrix::Vec3 fwd = (tv.axisMode == 0)
                                     ? Matrix::Vec3{0.0f, 0.0f, tv.dirSign}
                                     : Matrix::Vec3{tv.dirSign, 0.0f, 0.0f};
        const Matrix::Vec3 toPlayer = playerPos - tv.position;
        const float fwdDist = Matrix::Vec3::dot(toPlayer, fwd);
        const float latDist = (toPlayer - fwd * fwdDist).length();
        if (fwdDist > 0.0f && fwdDist < 22.0f && latDist < 3.4f) {
            desired = (fwdDist < 9.0f) ? 0.0f : tv.targetSpeedMps * 0.35f;
        }
        // Check same-lane traffic vehicle ahead
        for (std::size_t j = 0; j < traffic_.size(); ++j) {
            if (i == j) continue;
            const auto& other = traffic_[j];
            if (other.axisMode != tv.axisMode || other.dirSign != tv.dirSign) continue;
            if (std::abs(other.laneCoord - tv.laneCoord) > 1.5f) continue;
            const float gap = (other.travelCoord - tv.travelCoord) * tv.dirSign;
            if (gap > 0.0f && gap < 14.0f) {
                desired = std::min(desired, (gap < 7.5f) ? 0.0f : other.speedMps * 0.8f);
            }
        }

        const bool braking = (desired < tv.speedMps - 0.5f);
        tv.brakeGlow = braking ? 1.0f : 0.25f;
        const float accel = braking ? 12.0f : 4.5f;
        tv.speedMps += (desired - tv.speedMps) * std::min(1.0f, accel * dt);
        tv.travelCoord += tv.speedMps * tv.dirSign * dt;
        if (tv.travelCoord > limitMax) {
            tv.travelCoord = limitMin;
            tv.prevPosition = (tv.axisMode == 0)
                                  ? Matrix::Vec3{tv.laneCoord, kAsphaltY + 0.28f, tv.travelCoord}
                                  : Matrix::Vec3{tv.travelCoord, kAsphaltY + 0.28f, tv.laneCoord};
        }
        if (tv.travelCoord < limitMin) {
            tv.travelCoord = limitMax;
            tv.prevPosition = (tv.axisMode == 0)
                                  ? Matrix::Vec3{tv.laneCoord, kAsphaltY + 0.28f, tv.travelCoord}
                                  : Matrix::Vec3{tv.travelCoord, kAsphaltY + 0.28f, tv.laneCoord};
        }

        tv.position = (tv.axisMode == 0)
                          ? Matrix::Vec3{tv.laneCoord, kAsphaltY + 0.28f, tv.travelCoord}
                          : Matrix::Vec3{tv.travelCoord, kAsphaltY + 0.28f, tv.laneCoord};
        tv.wheelSpin = std::fmod(tv.wheelSpin + (tv.speedMps / 0.33f) * dt, kTwoPi);

        if (tv.collider.isValid()) {
            physics.setPosition(tv.collider, tv.position);
            physics.setRotation(tv.collider, Matrix::Quat::fromAxisAngle({0.0f, 1.0f, 0.0f}, tv.yawRadians));
        }
    }
}

void CityWorld::updateEffects(const VehicleTelemetry& telemetry,
                              const std::array<WheelRuntimeState, 4>& wheels,
                              float dt) {
    for (std::size_t i = 0; i < smoke_.size();) {
        smoke_[i].age += dt;
        smoke_[i].pos += smoke_[i].vel * dt;
        smoke_[i].vel *= std::max(0.0f, 1.0f - 2.2f * dt);
        smoke_[i].vel.y += 0.9f * dt;
        smoke_[i].scale += 1.6f * dt;
        if (smoke_[i].age >= smoke_[i].life) {
            smoke_[i] = smoke_.back();
            smoke_.pop_back();
        } else {
            ++i;
        }
    }

    if (telemetry.tireSlipMax > 0.28f && smoke_.size() < 96u) {
        for (int wi = 2; wi < 4; ++wi) {
            const auto& w = wheels[static_cast<std::size_t>(wi)];
            if (!w.grounded || w.slipFactor < 0.25f) continue;
            const Matrix::Vec3 worldPos = telemetry.position + telemetry.rotation.rotate(
                Matrix::Vec3{w.hubLocalOffset.x, 0.08f, w.hubLocalOffset.z});
            TireSmokeParticle p;
            p.pos = worldPos;
            p.vel = -telemetry.velocity * 0.15f + Matrix::Vec3{0.0f, 0.85f, 0.0f};
            p.life = 0.65f + w.slipFactor * 0.35f;
            p.scale = 0.75f;
            smoke_.push_back(p);
        }
    }
}

const char* CityWorld::atmosphereName(AtmospherePreset preset) noexcept {
    switch (preset) {
    case AtmospherePreset::GoldenSunset: return "Golden sunset";
    case AtmospherePreset::CrispNoon:    return "Crisp noon";
    case AtmospherePreset::MidnightRain: return "Midnight rain";
    case AtmospherePreset::MorningMist:  return "Morning mist";
    case AtmospherePreset::Count:        break;
    }
    return "Golden sunset";
}

void CityWorld::setAtmosphere(AtmospherePreset preset, Matrix::Renderer3D& renderer) const noexcept {
    Matrix::DirectionalLight3D sun;
    Matrix::Environment3D env;
    env.enableSkyDome = true;
    env.hdrLinearOutput = true;

    switch (preset) {
    case AtmospherePreset::GoldenSunset:
        sun.direction = Matrix::Vec3{-0.62f, -0.30f, 0.72f}.normalized();
        sun.color = Matrix::Color::fromRgba8(255, 186, 118);
        sun.intensity = 4.6f;
        sun.castShadows = true;
        sun.shadowOrthoRadius = 130.0f;
        env.skyZenithColor = Matrix::Color::fromRgba8(38, 62, 128);
        env.skyHorizonColor = Matrix::Color::fromRgba8(242, 148, 92);
        env.fogColor = Matrix::Color::fromRgba8(224, 152, 114);
        env.fogDensity = 0.0020f;
        env.fogHeightFalloff = 0.022f;
        env.ambientIntensity = 0.46f;
        env.cloudCoverage = 0.42f;
        env.starIntensity = 0.12f;
        env.wetSurface = 0.18f;
        break;
    case AtmospherePreset::CrispNoon:
        sun.direction = Matrix::Vec3{-0.35f, -0.88f, 0.32f}.normalized();
        sun.color = Matrix::Color::fromRgba8(255, 250, 240);
        sun.intensity = 4.2f;
        sun.castShadows = true;
        sun.shadowOrthoRadius = 130.0f;
        env.skyZenithColor = Matrix::Color::fromRgba8(36, 98, 198);
        env.skyHorizonColor = Matrix::Color::fromRgba8(168, 206, 242);
        env.fogColor = Matrix::Color::fromRgba8(176, 208, 236);
        env.fogDensity = 0.0012f;
        env.fogHeightFalloff = 0.015f;
        env.ambientIntensity = 0.56f;
        env.cloudCoverage = 0.30f;
        env.starIntensity = 0.0f;
        env.wetSurface = 0.0f;
        break;
    case AtmospherePreset::MidnightRain:
        sun.direction = Matrix::Vec3{0.42f, -0.52f, -0.74f}.normalized();
        sun.color = Matrix::Color::fromRgba8(120, 152, 228);
        sun.intensity = 0.95f;
        sun.castShadows = true;
        sun.shadowOrthoRadius = 90.0f;
        env.skyZenithColor = Matrix::Color::fromRgba8(6, 12, 28);
        env.skyHorizonColor = Matrix::Color::fromRgba8(24, 38, 74);
        env.fogColor = Matrix::Color::fromRgba8(22, 32, 58);
        env.fogDensity = 0.0026f;
        env.fogHeightFalloff = 0.028f;
        env.ambientIntensity = 0.34f;
        env.cloudCoverage = 0.52f;
        env.starIntensity = 0.85f;
        env.wetSurface = 0.88f;
        break;
    case AtmospherePreset::MorningMist:
        sun.direction = Matrix::Vec3{0.72f, -0.34f, 0.58f}.normalized();
        sun.color = Matrix::Color::fromRgba8(255, 224, 188);
        sun.intensity = 3.4f;
        sun.castShadows = true;
        sun.shadowOrthoRadius = 120.0f;
        env.skyZenithColor = Matrix::Color::fromRgba8(62, 108, 168);
        env.skyHorizonColor = Matrix::Color::fromRgba8(212, 218, 228);
        env.fogColor = Matrix::Color::fromRgba8(196, 208, 224);
        env.fogDensity = 0.0028f;
        env.fogHeightFalloff = 0.036f;
        env.ambientIntensity = 0.54f;
        env.cloudCoverage = 0.45f;
        env.starIntensity = 0.0f;
        env.wetSurface = 0.35f;
        break;
    case AtmospherePreset::Count:
        break;
    }

    renderer.setSunLight(sun);
    renderer.setEnvironment(env);
}

void CityWorld::renderWorld(Matrix::Renderer3D& renderer,
                            const Matrix::Camera3D& camera,
                            AtmospherePreset atmosphere,
                            const VehicleSim& activeVehicle,
                            int activeCarIdx,
                            bool cockpitCameraMode,
                            float worldTime,
                            float renderAlpha) {
    const float alpha = std::clamp(renderAlpha, 0.0f, 1.0f);
    const bool isNight = (atmosphere == AtmospherePreset::MidnightRain);
    const bool isSunset = (atmosphere == AtmospherePreset::GoldenSunset || atmosphere == AtmospherePreset::MorningMist);
    const float windowEmissiveScale = isNight ? 1.85f : (isSunset ? 0.55f : 0.08f);
    const float lampEmissiveScale = isNight ? 3.8f : (isSunset ? 2.1f : 0.35f);

    // Populate closest 8 dynamic PointLights (Headlights + Brake lights + Streetlamps)
    renderer.clearPointLights();
    const auto& tel = activeVehicle.telemetry();
    const Matrix::Vec3 renderPos = activeVehicle.interpolatedPosition(alpha);
    const Matrix::Quat renderRot = activeVehicle.interpolatedRotation(alpha);
    const Matrix::Vec3 fwd = renderRot.rotate({0.0f, 0.0f, 1.0f});
    const Matrix::Vec3 right = renderRot.rotate({1.0f, 0.0f, 0.0f});

    if (tel.headlightsOn && (isNight || isSunset)) {
        const float beamInt = isNight ? 16.0f : 4.2f;
        renderer.addPointLight({renderPos + fwd * 14.0f - right * 0.72f + Matrix::Vec3{0, 1.05f, 0}, Matrix::Color::fromRgba8(245, 248, 255), beamInt, 24.0f});
        renderer.addPointLight({renderPos + fwd * 14.0f + right * 0.72f + Matrix::Vec3{0, 1.05f, 0}, Matrix::Color::fromRgba8(245, 248, 255), beamInt, 24.0f});
    }
    if (tel.brakeLightsOn) {
        renderer.addPointLight({renderPos - fwd * 2.4f + Matrix::Vec3{0, 0.65f, 0}, Matrix::Color::fromRgba8(255, 36, 36), isNight ? 10.0f : 5.0f, 10.0f});
    }

    if (isNight || isSunset) {
        struct LampDist { float dSq; std::size_t idx; };
        std::vector<LampDist> nearLamps;
        nearLamps.reserve(streetLamps_.size());
        for (std::size_t i = 0; i < streetLamps_.size(); ++i) {
            const float dSq = Matrix::Vec3::distanceSq(camera.position + camera.forward() * 14.0f, streetLamps_[i].position);
            if (dSq < 68.0f * 68.0f) nearLamps.push_back({dSq, i});
        }
        std::sort(nearLamps.begin(), nearLamps.end(), [](const LampDist& a, const LampDist& b) { return a.dSq < b.dSq; });
        const std::size_t budget = isNight ? 4u : 3u;
        for (std::size_t k = 0; k < std::min(budget, nearLamps.size()); ++k) {
            const auto& sl = streetLamps_[nearLamps[k].idx];
            renderer.addPointLight({sl.position, sl.color, isNight ? sl.intensity : sl.intensity * 0.55f, sl.range});
        }
    }

    // Draw Spatial City Chunks with LOD switching (hero detail <= 205m, skyline tower proxy > 205m) & frustum culling
    constexpr float kLodSwitchDistSq = 205.0f * 205.0f;
    const Matrix::Vec3 camFwd = camera.forward().normalized({0.0f, 0.0f, 1.0f});
    for (const auto& batch : chunks_) {
        if (batch.lodTier != 0) {
            const float adx = batch.lodAnchorX - camera.position.x;
            const float adz = batch.lodAnchorZ - camera.position.z;
            const float anchorDistSq = adx * adx + adz * adz;
            if (batch.lodTier == 1 && anchorDistSq > kLodSwitchDistSq) continue;
            if (batch.lodTier == 2 && anchorDistSq <= kLodSwitchDistSq) continue;
        }
        const Matrix::Vec3 cMid = (batch.bounds.min + batch.bounds.max) * 0.5f;
        const float cRad = (batch.bounds.max - batch.bounds.min).length() * 0.5f;
        const Matrix::Vec3 toChunk = cMid - camera.position;
        const float maxViewDist = 470.0f + cRad;
        if (toChunk.lengthSq() > maxViewDist * maxViewDist) continue;
        if (Matrix::Vec3::dot(toChunk, camFwd) < -(cRad + 35.0f)) continue;

        Matrix::MeshDrawDesc desc;
        desc.mesh = batch.mesh;
        desc.model = Matrix::Mat4::identity();
        desc.castShadows = batch.castShadows;
        const auto& tmpl = materials_[batch.materialId];
        desc.material = tmpl.baseMaterial;
        if (tmpl.litInteriorNightGlow) {
            desc.material.emissiveIntensity = windowEmissiveScale;
        } else if (tmpl.lampBulbGlow) {
            desc.material.emissiveIntensity = lampEmissiveScale;
        } else if (tmpl.billboardGlow) {
            desc.material.emissiveIntensity = isNight ? 1.85f : 1.05f;
        }
        renderer.submitMesh(desc);
    }

    // Draw AI Traffic Cars within draw distance (190m) using interpolated fixedAlpha pose
    const float maxTrafficDistSq = 190.0f * 190.0f;
    for (const auto& tv : traffic_) {
        const Matrix::Vec3 tvPos = Matrix::Vec3::lerp(tv.prevPosition, tv.position, alpha);
        if (Matrix::Vec3::distanceSq(camera.position, tvPos) > maxTrafficDistSq) continue;
        const float tvYaw = tv.prevYawRadians + (tv.yawRadians - tv.prevYawRadians) * alpha;
        const float tvSpin = tv.prevWheelSpin + (tv.wheelSpin - tv.prevWheelSpin) * alpha;
        const Matrix::Mat4 tModel = Matrix::Math3D::trs(tvPos, Matrix::Quat::fromAxisAngle({0, 1, 0}, tvYaw), {1.0f, 1.0f, 1.0f});
        const int vIdx = std::clamp(tv.modelVariant, 0, 4);
        for (const auto& part : trafficChassis_[static_cast<std::size_t>(vIdx)]) {
            Matrix::MeshDrawDesc desc;
            desc.mesh = part.mesh;
            desc.model = tModel * part.nodeTransform;
            desc.material = materials_[part.materialId].baseMaterial;
            desc.castShadows = true;
            renderer.submitMesh(desc);
        }
        for (int wi = 0; wi < 4; ++wi) {
            const auto& wp = trafficWheels_[static_cast<std::size_t>(vIdx)][static_cast<std::size_t>(wi)];
            if (!wp.mesh.isValid()) continue;
            const Matrix::Vec3 hub = trafficWheelHubs_[static_cast<std::size_t>(vIdx)][static_cast<std::size_t>(wi)];
            const Matrix::Mat4 wMat = tModel * Matrix::Math3D::translation(hub) *
                                      Matrix::Math3D::fromQuat(Matrix::Quat::fromAxisAngle({1, 0, 0}, tvSpin)) *
                                      wp.nodeTransform;
            Matrix::MeshDrawDesc desc;
            desc.mesh = wp.mesh;
            desc.model = wMat;
            desc.material = materials_[wp.materialId].baseMaterial;
            renderer.submitMesh(desc);
        }
        // Small traffic taillights glow
        if (isNight || isSunset || tv.brakeGlow > 0.5f) {
            const float g = isNight ? std::max(1.2f, tv.brakeGlow * 2.5f) : (tv.brakeGlow > 0.5f ? 2.2f : 0.0f);
            if (g > 0.1f) {
                for (float side : {-0.62f, 0.62f}) {
                    Matrix::MeshDrawDesc td;
                    td.mesh = renderer.cubeMesh();
                    td.model = tModel * Matrix::Math3D::trs({side, 0.62f, -2.02f}, Matrix::Quat::identity(), {0.26f, 0.12f, 0.10f});
                    td.material = materials_[matTailGlowRed_].baseMaterial;
                    td.material.emissiveIntensity = g;
                    td.castShadows = false;
                    renderer.submitMesh(td);
                }
            }
        }
    }

    // Draw Active Player Vehicle (interpolated pose for zero stutter at any FPS!)
    {
        const auto& vis = carVisual(activeCarIdx);
        const Matrix::Mat4 carModel = Matrix::Math3D::trs(renderPos, renderRot, {1.0f, 1.0f, 1.0f});
        const float emIntensity = tel.headlightsOn ? (isNight ? 3.2f : 1.7f) : 0.15f;

        if (!cockpitCameraMode) {
            for (const auto& part : vis.chassisParts) {
                Matrix::MeshDrawDesc desc;
                desc.mesh = part.mesh;
                desc.model = carModel * part.nodeTransform;
                desc.material = materials_[part.materialId].baseMaterial;
                desc.material.emissiveIntensity = emIntensity;
                desc.castShadows = true;
                renderer.submitMesh(desc);
            }
        } else {
            // Render interior cockpit shell + exterior front hood/wheels visible through windshield
            for (const auto& part : vis.chassisParts) {
                Matrix::MeshDrawDesc desc;
                desc.mesh = part.mesh;
                desc.model = carModel * part.nodeTransform;
                desc.material = materials_[part.materialId].baseMaterial;
                desc.material.emissiveIntensity = emIntensity;
                desc.castShadows = true;
                renderer.submitMesh(desc);
            }
            for (const auto& part : vis.interiorStaticParts) {
                Matrix::MeshDrawDesc desc;
                desc.mesh = part.mesh;
                desc.model = carModel * part.nodeTransform;
                desc.material = materials_[part.materialId].baseMaterial;
                desc.material.emissiveIntensity = isNight ? 1.5f : 0.45f;
                desc.castShadows = false;
                renderer.submitMesh(desc);
            }
            if (vis.hasFlywheel) {
                Matrix::MeshDrawDesc fwDesc;
                fwDesc.mesh = vis.flywheelPart.mesh;
                fwDesc.model = carModel * Matrix::Math3D::translation(vis.flywheelPivot) *
                               Matrix::Math3D::fromQuat(Matrix::Quat::fromAxisAngle({0, 0, 1}, -tel.flywheelAngleRad)) *
                               vis.flywheelPart.nodeTransform;
                fwDesc.material = materials_[vis.flywheelPart.materialId].baseMaterial;
                fwDesc.castShadows = false;
                renderer.submitMesh(fwDesc);
            }
        }

        const auto& wheelStates = activeVehicle.wheels();
        const auto& spec = activeVehicle.spec();
        for (int wi = 0; wi < 4; ++wi) {
            if (!vis.wheelValid[wi]) continue;
            const auto& wp = vis.wheelParts[static_cast<std::size_t>(wi)];
            const auto& ws = wheelStates[static_cast<std::size_t>(wi)];
            Matrix::Vec3 hub = vis.wheelHubs[static_cast<std::size_t>(wi)];
            // Align wheel center directly with live suspension strut travel
            hub.y = ws.hubLocalOffset.y - std::clamp(ws.hitDistance - spec.wheelRadius, 0.0f, spec.suspensionRestLen);

            const Matrix::Mat4 wheelRot = Matrix::Math3D::fromQuat(
                Matrix::Quat::fromAxisAngle({0.0f, 1.0f, 0.0f}, ws.visualSteerRad) *
                Matrix::Quat::fromAxisAngle({1.0f, 0.0f, 0.0f}, ws.spinAngleRad));
            Matrix::MeshDrawDesc wd;
            wd.mesh = wp.mesh;
            wd.model = carModel * Matrix::Math3D::translation(hub) * wheelRot * wp.nodeTransform;
            wd.material = materials_[wp.materialId].baseMaterial;
            wd.castShadows = true;
            renderer.submitMesh(wd);
        }

        // Active emissive chassis glow + compact dynamic brake / reverse LED flares
        const float emBoost = tel.brakeLightsOn ? 3.2f : emIntensity;
        (void)emBoost;
        const float tailScaleZ = -spec.chassisHalfExtents.z + 0.08f;
        const float tailX = spec.trackHalfWidth * 0.68f;
        if (tel.brakeLightsOn) {
            for (float side : {-tailX, tailX}) {
                Matrix::MeshDrawDesc bd;
                bd.mesh = renderer.cubeMesh();
                bd.model = carModel * Matrix::Math3D::trs({side, 0.62f, tailScaleZ}, Matrix::Quat::identity(), {0.14f, 0.055f, 0.04f});
                bd.material = materials_[matTailGlowRed_].baseMaterial;
                bd.material.emissiveIntensity = 4.0f;
                bd.castShadows = false;
                renderer.submitMesh(bd);
            }
        }
        if (tel.reverseLightsOn) {
            for (float side : {-tailX * 0.56f, tailX * 0.56f}) {
                Matrix::MeshDrawDesc rd;
                rd.mesh = renderer.cubeMesh();
                rd.model = carModel * Matrix::Math3D::trs({side, 0.60f, tailScaleZ}, Matrix::Quat::identity(), {0.11f, 0.045f, 0.04f});
                rd.material = materials_[matReverseGlowWhite_].baseMaterial;
                rd.castShadows = false;
                renderer.submitMesh(rd);
            }
        }
    }

    // Draw drifting tire smoke particles
    if (meshQuadPlane_.isValid()) {
        const Matrix::Vec3 toCamLook = camera.forward();
        const Matrix::Quat bbRot = Matrix::Quat::fromAxisAngle({0, 1, 0}, std::atan2(-toCamLook.x, -toCamLook.z)) *
                                  Matrix::Quat::fromAxisAngle({1, 0, 0}, kPi * 0.5f);
        for (const auto& sp : smoke_) {
            const float t = sp.age / sp.life;
            const float fade = std::max(0.0f, 1.0f - t) * 0.42f;
            Matrix::MeshDrawDesc pd;
            pd.mesh = meshQuadPlane_;
            pd.model = Matrix::Math3D::trs(sp.pos, bbRot, {sp.scale, 1.0f, sp.scale});
            pd.material = materials_[matSmoke_].baseMaterial;
            pd.material.albedoColor.a = fade;
            pd.castShadows = false;
            renderer.submitMesh(pd);
        }
    }
    (void)worldTime;
}

void CityWorld::renderCheckpointGate(Matrix::Renderer3D& renderer,
                                     Matrix::Vec3 pos,
                                     float worldTime) const {
    if (!renderer.cylinderMesh().isValid()) return;
    const float pulse = 0.25f + 0.12f * std::sin(worldTime * 4.5f);
    for (float side : {-4.8f, 4.8f}) {
        Matrix::MeshDrawDesc pillar;
        pillar.mesh = renderer.cylinderMesh();
        pillar.model = Matrix::Math3D::trs({pos.x + side, pos.y + 4.5f, pos.z}, Matrix::Quat::identity(), {0.45f, 9.0f, 0.45f});
        pillar.material = materials_[matCheckpointRing_].baseMaterial;
        pillar.material.albedoColor.a = pulse + 0.22f;
        pillar.castShadows = false;
        renderer.submitMesh(pillar);
    }
    Matrix::MeshDrawDesc arch;
    arch.mesh = renderer.cubeMesh();
    arch.model = Matrix::Math3D::trs({pos.x, pos.y + 8.6f, pos.z}, Matrix::Quat::identity(), {10.4f, 0.55f, 0.7f});
    arch.material = materials_[matCheckpointRing_].baseMaterial;
    arch.material.albedoColor.a = 0.65f;
    arch.castShadows = false;
    renderer.submitMesh(arch);
}

std::string CityWorld::districtNameAt(Matrix::Vec3 pos) const noexcept {
    if (pos.x >= 180.0f && pos.x <= 360.0f && pos.z >= -90.0f && pos.z <= 180.0f) {
        return "Central Park";
    }
    if (pos.x >= 360.0f) {
        return "East Harbor";
    }
    if (std::abs(pos.x) <= 180.0f && std::abs(pos.z) <= 180.0f) {
        return "Downtown";
    }
    if (pos.z >= 195.0f && pos.z <= 330.0f && std::abs(pos.x) <= 25.0f) {
        return "Skybridge Overpass";
    }
    return "Midtown";
}

Matrix::Vec3 CityWorld::nearestRoadRespawn(Matrix::Vec3 pos, float& outYaw) const noexcept {
    const float snapX = std::clamp(std::round(pos.x / kBlockStride) * kBlockStride,
                                   static_cast<float>(kGridMin) * kBlockStride,
                                   static_cast<float>(kGridMax) * kBlockStride);
    const float snapZ = std::clamp(std::round(pos.z / kBlockStride) * kBlockStride,
                                   static_cast<float>(kGridMin) * kBlockStride,
                                   static_cast<float>(kGridMax) * kBlockStride);
    if (std::abs(pos.x - snapX) < std::abs(pos.z - snapZ)) {
        outYaw = 0.0f;
        return {snapX, 0.35f, std::clamp(pos.z, -500.0f, 500.0f)};
    }
    outYaw = kPi * 0.5f;
    return {std::clamp(pos.x, -500.0f, 500.0f), 0.35f, snapZ};
}

void CityWorld::shutdown(Matrix::Renderer3D& renderer,
                         Matrix::Physics3D::IPhysicsWorld3D& physics) noexcept {
    for (auto& tv : traffic_) {
        if (tv.collider.isValid()) physics.destroyBody(tv.collider);
    }
    traffic_.clear();

    for (auto& c : chunks_) renderer.destroyMesh(c.mesh);
    chunks_.clear();

    for (auto& pc : playerCars_) {
        for (auto& p : pc.chassisParts) renderer.destroyMesh(p.mesh);
        for (auto& w : pc.wheelParts) renderer.destroyMesh(w.mesh);
        for (auto& ip : pc.interiorStaticParts) renderer.destroyMesh(ip.mesh);
        renderer.destroyMesh(pc.flywheelPart.mesh);
    }
    for (auto& tc : trafficChassis_) {
        for (auto& p : tc) renderer.destroyMesh(p.mesh);
        tc.clear();
    }
    for (auto& twArr : trafficWheels_) {
        for (auto& w : twArr) renderer.destroyMesh(w.mesh);
    }
    renderer.destroyMesh(meshQuadPlane_);

    for (auto& [k, tex] : textureCache_) {
        (void)k;
        renderer.destroyTexture(tex);
    }
    textureCache_.clear();
}

} // namespace HorizonCity
