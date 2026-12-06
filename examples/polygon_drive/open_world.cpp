#include "open_world.hpp"

#include "matrix/renderer2d/texture.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>

namespace fs = std::filesystem;

namespace PolygonDrive {
namespace {

constexpr float kPi = 3.14159265358979323846f;

float clampf(float v, float lo, float hi) noexcept {
    return std::max(lo, std::min(hi, v));
}

float lerpf(float a, float b, float t) noexcept {
    return a + (b - a) * t;
}

std::uint32_t hashU32(std::uint32_t x) noexcept {
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

float hashFloat01(int ix, int iz, int salt) noexcept {
    const std::uint32_t h = hashU32(static_cast<std::uint32_t>(ix * 73856093) ^
                                    static_cast<std::uint32_t>(iz * 19349663) ^
                                    static_cast<std::uint32_t>(salt * 83492791));
    return static_cast<float>(h & 0x00FFFFFFU) / static_cast<float>(0x01000000U);
}

Matrix::Vec3 catmullRom(const Matrix::Vec3& p0,
                        const Matrix::Vec3& p1,
                        const Matrix::Vec3& p2,
                        const Matrix::Vec3& p3,
                        float t) noexcept {
    const float t2 = t * t;
    const float t3 = t2 * t;
    return (p1 * 2.0f +
            (p2 - p0) * t +
            (p0 * 2.0f - p1 * 5.0f + p2 * 4.0f - p3) * t2 +
            (p1 * 3.0f - p0 - p2 * 3.0f + p3) * t3) *
           0.5f;
}

std::string toLowerAscii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return s;
}

std::uint64_t makeChunkKey(int cx, int cz, std::uint32_t matIdx) noexcept {
    const std::uint64_t ux = static_cast<std::uint64_t>(static_cast<std::uint16_t>(cx + 512));
    const std::uint64_t uz = static_cast<std::uint64_t>(static_cast<std::uint16_t>(cz + 512));
    return (ux << 44) | (uz << 24) | static_cast<std::uint64_t>(matIdx & 0xFFFFFFU);
}

std::int64_t makeCellKey(int cx, int cz) noexcept {
    return (static_cast<std::int64_t>(cx) << 32) ^ static_cast<std::uint32_t>(cz);
}

} // namespace

void OpenWorld::locateAssetsRoot() {
    const std::array<std::string, 5> candidates{
        "C:/GameDev/Game Assets",
        "C:/gamedev/gameassets",
        "../Game Assets",
        "../../Game Assets",
        "assets",
    };
    for (const auto& c : candidates) {
        std::error_code ec;
        if (fs::exists(c, ec) && fs::exists(fs::path(c) / "3D" / "Cars" / "Models", ec)) {
            assetsRoot_ = c;
            hasExternalAssets_ = true;
            return;
        }
    }
    hasExternalAssets_ = false;
}

void OpenWorld::loadVehicleCpus(std::atomic<float>& progress) {
    const std::array<std::string, 5> carFiles{
        "Car_01.glb", "Car_02.glb", "Car_03.glb", "Car_04.glb", "Car_05.glb"
    };
    const std::array<std::string, 5> intFiles{
        "Car_01_Interior.glb", "Car_02_Interior.glb", "Car_03_Interior.glb",
        "Car_04_Interior.glb", "Car_05_Interior.glb"
    };
    const std::array<std::string, 5> carTexFiles{
        "Car_01.png", "Car_02.png", "Car_03.png", "Car_04.png", "Car_05.png"
    };
    const std::array<std::string, 5> intTexFiles{
        "Car_Interior_01.png", "Car_02_Interior.png", "Car_03_Interior.png",
        "Car_04_Interior.png", "Car_05_Interior.png"
    };
    const std::array<Matrix::Color, 5> fallbackColors{
        Matrix::Color::fromRgba8(244, 198, 32),  // Yellow Sport
        Matrix::Color::fromRgba8(230, 56, 48),   // Supercar Red
        Matrix::Color::fromRgba8(48, 134, 232),  // Rally Blue
        Matrix::Color::fromRgba8(238, 126, 28),  // Muscle Orange
        Matrix::Color::fromRgba8(242, 242, 245), // Street White
    };

    for (int i = 0; i < 5; ++i) {
        LoadedCarCpu& car = carCpus_[static_cast<std::size_t>(i)];
        car.wheelHubs = {
            Matrix::Vec3{-0.86f, 0.34f,  1.38f},
            Matrix::Vec3{ 0.86f, 0.34f,  1.38f},
            Matrix::Vec3{-0.86f, 0.34f, -1.26f},
            Matrix::Vec3{ 0.86f, 0.34f, -1.26f},
        };

        if (hasExternalAssets_) {
            const std::string carTexPath = (fs::path(assetsRoot_) / "3D" / "Cars" / "Textures" / carTexFiles[static_cast<std::size_t>(i)]).string();
            const std::string intTexPath = (fs::path(assetsRoot_) / "3D" / "Cars" / "Textures" / intTexFiles[static_cast<std::size_t>(i)]).string();
            const fs::path carPath = fs::path(assetsRoot_) / "3D" / "Cars" / "Models" / carFiles[static_cast<std::size_t>(i)];
            auto glb = Matrix::MeshBuilder::loadGlbFile(carPath.string());
            if (glb.isOk()) {
                for (auto& sub : glb.value()) {
                    if (sub.geometry.vertices.empty() || sub.geometry.indices.empty()) continue;
                    CarSubPartCpu part{};
                    part.geometry = std::move(sub.geometry);
                    // loadGlbFile already bakes nodeWorldTransform into geometry.vertices!
                    part.nodeTransform = Matrix::Mat4::identity();
                    part.baseColor = sub.baseColorFactor;
                    part.emissiveColor = sub.emissiveFactor;
                    part.metallic = sub.metallicFactor;
                    part.roughness = sub.roughnessFactor;
                    part.embeddedTex = std::move(sub.embeddedTextureBytes);
                    part.externalTexPath = carTexPath;
                    part.nodeName = sub.nodeName;

                    const std::string low = toLowerAscii(part.nodeName);
                    if (low.find("wheel") != std::string::npos || low.find("tire") != std::string::npos) {
                        const Matrix::Vec3 p = part.geometry.bounds.center();
                        int wIdx = -1;
                        if (p.z >= 0.0f && p.x <= 0.0f) wIdx = 0;
                        else if (p.z >= 0.0f && p.x > 0.0f) wIdx = 1;
                        else if (p.z < 0.0f && p.x <= 0.0f) wIdx = 2;
                        else wIdx = 3;
                        if (!car.wheelValid[wIdx]) {
                            for (auto& v : part.geometry.vertices) {
                                v.position = v.position - p;
                            }
                            part.geometry.recomputeBounds();
                            car.wheelHubs[wIdx] = p;
                            car.wheelParts[wIdx] = std::move(part);
                            car.wheelValid[wIdx] = true;
                        } else {
                            car.chassisParts.push_back(std::move(part));
                        }
                    } else {
                        car.chassisParts.push_back(std::move(part));
                    }
                }

                // Recenter entire GLB vehicle horizontally (X/Z) and align tires flush with BeamVehicleSim road plane
                if (car.wheelValid[0] && car.wheelValid[1] && car.wheelValid[2] && car.wheelValid[3]) {
                    const float avgX = (car.wheelHubs[0].x + car.wheelHubs[1].x + car.wheelHubs[2].x + car.wheelHubs[3].x) * 0.25f;
                    const float avgZ = (car.wheelHubs[0].z + car.wheelHubs[1].z + car.wheelHubs[2].z + car.wheelHubs[3].z) * 0.25f;
                    const float avgY = (car.wheelHubs[0].y + car.wheelHubs[1].y + car.wheelHubs[2].y + car.wheelHubs[3].y) * 0.25f;
                    // At rest, physics hub world Y is roadY + 0.56 and pos_.y is roadY + 0.22 => local hub Y ~ +0.34 above pos_.y,
                    // wait: rest hub in BeamVehicleSim is mountHeightY (0.36) - 0.14 = 0.22 above pos_.y!
                    const Matrix::Vec3 shift{avgX, avgY - 0.22f, avgZ};
                    for (auto& cp : car.chassisParts) {
                        for (auto& v : cp.geometry.vertices) v.position = v.position - shift;
                        cp.geometry.recomputeBounds();
                    }
                    for (int w = 0; w < 4; ++w) {
                        car.wheelHubs[w] = car.wheelHubs[w] - shift;
                    }
                }
            }

            const fs::path intPath = fs::path(assetsRoot_) / "3D" / "Cars" / "Models" / intFiles[static_cast<std::size_t>(i)];
            auto intGlb = Matrix::MeshBuilder::loadGlbFile(intPath.string());
            if (intGlb.isOk()) {
                for (auto& sub : intGlb.value()) {
                    if (sub.geometry.vertices.empty() || sub.geometry.indices.empty()) continue;
                    CarSubPartCpu part{};
                    part.geometry = std::move(sub.geometry);
                    part.nodeTransform = Matrix::Mat4::identity();
                    part.baseColor = sub.baseColorFactor;
                    part.metallic = sub.metallicFactor;
                    part.roughness = sub.roughnessFactor;
                    part.embeddedTex = std::move(sub.embeddedTextureBytes);
                    part.externalTexPath = intTexPath;
                    part.nodeName = sub.nodeName;
                    car.interiorParts.push_back(std::move(part));
                }
            }
        }

        // Clean procedural low-poly backup if external GLB wasn't present
        if (car.chassisParts.empty()) {
            CarSubPartCpu body{};
            body.baseColor = Matrix::Color::fromRgba8(244, 198, 32);
            body.roughness = 0.25f;
            body.metallic = 0.35f;
            // Simple wedge/box mesh
            const float hx = 0.90f, hy = 0.36f, hz = 2.10f;
            const std::array<Matrix::Vec3, 8> corners{
                Matrix::Vec3{-hx, 0.25f, -hz}, Matrix::Vec3{ hx, 0.25f, -hz},
                Matrix::Vec3{ hx, 0.25f,  hz}, Matrix::Vec3{-hx, 0.25f,  hz},
                Matrix::Vec3{-hx, 0.25f + hy * 2.0f, -hz}, Matrix::Vec3{ hx, 0.25f + hy * 2.0f, -hz},
                Matrix::Vec3{ hx, 0.25f + hy * 2.0f,  hz}, Matrix::Vec3{-hx, 0.25f + hy * 2.0f,  hz},
            };
            const int faces[6][4] = {
                {0,1,2,3}, {7,6,5,4}, {0,4,5,1}, {1,5,6,2}, {2,6,7,3}, {3,7,4,0}
            };
            const Matrix::Vec3 norms[6] = {
                {0,-1,0}, {0,1,0}, {0,0,-1}, {1,0,0}, {0,0,1}, {-1,0,0}
            };
            for (int f = 0; f < 6; ++f) {
                const std::uint32_t base = static_cast<std::uint32_t>(body.geometry.vertices.size());
                for (int k = 0; k < 4; ++k) {
                    Matrix::Vertex3D v{};
                    v.position = corners[faces[f][k]];
                    v.normal = norms[f];
                    v.uv = {static_cast<float>(k == 1 || k == 2), static_cast<float>(k >= 2)};
                    body.geometry.vertices.push_back(v);
                }
                body.geometry.indices.insert(body.geometry.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
            }
            body.geometry.recomputeBounds();
            car.chassisParts.push_back(std::move(body));
        }

        progress.store(0.10f + 0.06f * static_cast<float>(i + 1), std::memory_order_relaxed);
    }

    // Load stylized nature trees & KayKit buildings for dense open-world placement
    if (hasExternalAssets_) {
        const fs::path natureDir = fs::path(assetsRoot_) / "3D" / "Stylized Nature MegaKit" / "OBJ";
        const std::array<const char*, 4> treeNames{
            "CommonTree_1.obj", "CommonTree_3.obj", "Pine_1.obj", "Bush_Common.obj"
        };
        const std::array<Matrix::Color, 4> treeTints{
            Matrix::Color::fromRgba8(92, 184, 58),
            Matrix::Color::fromRgba8(78, 168, 50),
            Matrix::Color::fromRgba8(58, 138, 62),
            Matrix::Color::fromRgba8(112, 198, 64),
        };
        for (int t = 0; t < 4; ++t) {
            const fs::path p = natureDir / treeNames[static_cast<std::size_t>(t)];
            auto obj = Matrix::MeshBuilder::loadObjFile(p.string());
            if (obj.isOk() && !obj.value().vertices.empty()) {
                natureTreeMeshes_.push_back(std::move(obj.value()));
                natureTreeColors_.push_back(treeTints[static_cast<std::size_t>(t)]);
            }
        }

        const fs::path kaykitDir = fs::path(assetsRoot_) / "3D" / "KayKit_City_Builder_Bits_1.0_FREE" / "Assets" / "obj";
        const std::array<const char*, 6> bldNames{
            "building_A.obj", "building_B.obj", "building_C.obj",
            "building_D.obj", "building_E.obj", "building_F.obj"
        };
        const std::array<Matrix::Color, 6> bldTints{
            Matrix::Color::fromRgba8(232, 224, 206),
            Matrix::Color::fromRgba8(216, 148, 114),
            Matrix::Color::fromRgba8(178, 204, 226),
            Matrix::Color::fromRgba8(238, 212, 128),
            Matrix::Color::fromRgba8(192, 198, 208),
            Matrix::Color::fromRgba8(224, 172, 132),
        };
        for (int b = 0; b < 6; ++b) {
            const fs::path p = kaykitDir / bldNames[static_cast<std::size_t>(b)];
            auto obj = Matrix::MeshBuilder::loadObjFile(p.string());
            if (obj.isOk() && !obj.value().vertices.empty()) {
                cityBuildingMeshes_.push_back(std::move(obj.value()));
                cityBuildingColors_.push_back(bldTints[static_cast<std::size_t>(b)]);
            }
        }
    }
}

void OpenWorld::generateRoadNetwork() {
    // Grand sweeping curvy open-world circuit (~3.0 km)
    const std::vector<RoadSplineNode> mainCtrl{
        {   0.0f,  0.5f, -420.0f, 10.5f, false, true  }, // South Canyon Straight (Spawn vista!)
        {   0.0f,  0.5f, -240.0f, 10.5f, false, true  }, // Canyon Bridge approach
        {   0.0f,  4.2f, -135.0f,  9.8f, true,  true  }, // Canyon Arch Bridge
        {  35.0f,  0.6f,  -40.0f,  9.5f, false, false }, // Midtown South Entry
        { 140.0f,  0.6f,   55.0f,  9.5f, false, false }, // Downtown East Curve
        { 210.0f,  0.6f,  195.0f,  9.5f, false, false }, // Downtown North Exit
        { 360.0f,  2.4f,  310.0f,  9.0f, false, false }, // Harbor Overlook Curve
        { 440.0f,  7.5f,  450.0f,  8.5f, false, true  }, // North Mountain Climb
        { 220.0f, 16.0f,  550.0f,  8.5f, false, true  }, // High Ridge Panorama
        { -20.0f, 12.0f,  530.0f,  8.5f, true,  true  }, // North Gorge Skybridge
        {-260.0f,  5.5f,  440.0f,  8.8f, false, true  }, // West Pine Switchback 1
        {-430.0f,  2.5f,  260.0f,  8.8f, false, true  }, // West Pine Switchback 2
        {-390.0f,  0.8f,   55.0f,  9.2f, false, false }, // West Industrial Blvd
        {-250.0f,  0.6f, -155.0f,  9.2f, false, true  }, // West Canyon Curve
        {-130.0f,  0.5f, -340.0f, 10.0f, false, true  }, // South Canyon Return
    };

    const int nMain = static_cast<int>(mainCtrl.size());
    const int subPerSeg = 22;
    mainLoopNodes_.reserve(static_cast<std::size_t>(nMain * subPerSeg));
    for (int i = 0; i < nMain; ++i) {
        const auto& c0 = mainCtrl[(i - 1 + nMain) % nMain];
        const auto& c1 = mainCtrl[i];
        const auto& c2 = mainCtrl[(i + 1) % nMain];
        const auto& c3 = mainCtrl[(i + 2) % nMain];
        for (int s = 0; s < subPerSeg; ++s) {
            const float t = static_cast<float>(s) / static_cast<float>(subPerSeg);
            const Matrix::Vec3 p = catmullRom(
                {c0.x, c0.y, c0.z}, {c1.x, c1.y, c1.z}, {c2.x, c2.y, c2.z}, {c3.x, c3.y, c3.z}, t);
            RoadSplineNode node{};
            node.x = p.x;
            node.y = p.y;
            node.z = p.z;
            node.halfWidth = lerpf(c1.halfWidth, c2.halfWidth, t);
            node.isBridge = (c1.isBridge || c2.isBridge) && (t < 0.75f || c2.isBridge);
            node.isCanyon = (c1.isCanyon || c2.isCanyon);
            mainLoopNodes_.push_back(node);
        }
    }

    // Cross-city Downtown Boulevard connecting West Industrial (-390, 55) through Downtown Center (0, 55) to Harbor (410, 55)
    const std::vector<RoadSplineNode> crossCtrl{
        {-430.0f, 0.8f,   55.0f, 9.0f, false, false},
        {-220.0f, 0.6f,   55.0f, 9.5f, false, false},
        {   0.0f, 0.6f,   55.0f, 10.0f, false, false},
        { 140.0f, 0.6f,   55.0f, 9.5f, false, false},
        { 360.0f, 1.2f,  110.0f, 9.0f, false, false},
        { 460.0f, 2.2f,  230.0f, 9.0f, false, false},
        { 360.0f, 2.4f,  310.0f, 9.0f, false, false},
    };
    for (std::size_t i = 0; i + 1 < crossCtrl.size(); ++i) {
        const auto& c0 = crossCtrl[i > 0 ? i - 1 : 0];
        const auto& c1 = crossCtrl[i];
        const auto& c2 = crossCtrl[i + 1];
        const auto& c3 = crossCtrl[std::min(crossCtrl.size() - 1, i + 2)];
        for (int s = 0; s < 16; ++s) {
            const float t = static_cast<float>(s) / 16.0f;
            const Matrix::Vec3 p = catmullRom(
                {c0.x, c0.y, c0.z}, {c1.x, c1.y, c1.z}, {c2.x, c2.y, c2.z}, {c3.x, c3.y, c3.z}, t);
            RoadSplineNode node{};
            node.x = p.x;
            node.y = p.y;
            node.z = p.z;
            node.halfWidth = lerpf(c1.halfWidth, c2.halfWidth, t);
            crossLoopNodes_.push_back(node);
        }
    }

    // Record minimap segments
    for (std::size_t i = 0; i < mainLoopNodes_.size(); ++i) {
        const auto& a = mainLoopNodes_[i];
        const auto& b = mainLoopNodes_[(i + 1) % mainLoopNodes_.size()];
        if ((i % 2) == 0) {
            minimapRoads_.push_back({a.x, a.z, b.x, b.z, a.halfWidth, a.isBridge});
        }
    }
    for (std::size_t i = 0; i + 1 < crossLoopNodes_.size(); ++i) {
        const auto& a = crossLoopNodes_[i];
        const auto& b = crossLoopNodes_[i + 1];
        if ((i % 2) == 0) {
            minimapRoads_.push_back({a.x, a.z, b.x, b.z, a.halfWidth, false});
        }
    }

    // Spawn player at South Canyon straight looking north toward the bridge & canyon cliffs (like ui_4.png!)
    spawnPos_ = {0.0f, 1.15f, -355.0f};
    spawnYaw_ = 0.0f;
}

float OpenWorld::evalBaseTerrainHeight(float x, float z) const noexcept {
    // Rolling stylized hills around perimeter + canyon gorge around z = -135
    const float hills = std::sin(x * 0.011f) * std::cos(z * 0.012f) * 3.8f +
                        std::sin((x + z) * 0.022f) * 1.4f;
    const float ridgeDist = std::max(0.0f, (std::sqrt(x * x + z * z) - 520.0f) * 0.08f);
    float h = hills + ridgeDist;
    // Depress canyon river gorge under the canyon bridge at z in [-165, -105]
    if (z > -175.0f && z < -95.0f && std::abs(x) < 120.0f) {
        const float t = 1.0f - std::abs(z + 135.0f) / 40.0f;
        if (t > 0.0f) {
            h -= t * 9.0f;
        }
    }
    // Flatten Downtown plateau
    if (x > -240.0f && x < 240.0f && z > -60.0f && z < 260.0f) {
        h = 0.45f;
    }
    return h;
}

void OpenWorld::bakeRoadHeightGrid() {
    roadGrid_.assign(static_cast<std::size_t>(kGridRes * kGridRes), RoadGridCell{});
    terrainHeightGrid_.assign(static_cast<std::size_t>(kGridRes * kGridRes), 0.0f);

    auto projectSpline = [&](const std::vector<RoadSplineNode>& nodes, bool closed) {
        const std::size_t count = nodes.size();
        const std::size_t segCount = closed ? count : (count > 0 ? count - 1 : 0);
        for (std::size_t i = 0; i < segCount; ++i) {
            const auto& a = nodes[i];
            const auto& b = nodes[(i + 1) % count];
            const float dx = b.x - a.x;
            const float dz = b.z - a.z;
            const float segLen = std::sqrt(dx * dx + dz * dz);
            if (segLen < 1e-4f) continue;
            const float tx = dx / segLen;
            const float tz = dz / segLen;
            const float minX = std::min(a.x, b.x) - 34.0f;
            const float maxX = std::max(a.x, b.x) + 34.0f;
            const float minZ = std::min(a.z, b.z) - 34.0f;
            const float maxZ = std::max(a.z, b.z) + 34.0f;
            const int gx0 = std::max(0, static_cast<int>(std::floor((minX + kWorldHalfExtent) / kGridStep)));
            const int gx1 = std::min(kGridRes - 1, static_cast<int>(std::ceil((maxX + kWorldHalfExtent) / kGridStep)));
            const int gz0 = std::max(0, static_cast<int>(std::floor((minZ + kWorldHalfExtent) / kGridStep)));
            const int gz1 = std::min(kGridRes - 1, static_cast<int>(std::ceil((maxZ + kWorldHalfExtent) / kGridStep)));

            for (int gz = gz0; gz <= gz1; ++gz) {
                const float wz = -kWorldHalfExtent + static_cast<float>(gz) * kGridStep;
                for (int gx = gx0; gx <= gx1; ++gx) {
                    const float wx = -kWorldHalfExtent + static_cast<float>(gx) * kGridStep;
                    const float proj = clampf(((wx - a.x) * dx + (wz - a.z) * dz) / (segLen * segLen), 0.0f, 1.0f);
                    const float px = a.x + dx * proj;
                    const float pz = a.z + dz * proj;
                    const float py = lerpf(a.y, b.y, proj);
                    const float dist = std::sqrt((wx - px) * (wx - px) + (wz - pz) * (wz - pz));
                    RoadGridCell& cell = roadGrid_[static_cast<std::size_t>(gz * kGridRes + gx)];
                    if (dist < cell.distToCenter) {
                        cell.distToCenter = dist;
                        cell.roadHeight = py;
                        cell.roadHalfWidth = lerpf(a.halfWidth, b.halfWidth, proj);
                        cell.tangentX = tx;
                        cell.tangentZ = tz;
                        cell.isBridge = a.isBridge || b.isBridge;
                        cell.isCanyon = a.isCanyon || b.isCanyon;
                    }
                }
            }
        }
    };

    projectSpline(mainLoopNodes_, true);
    projectSpline(crossLoopNodes_, false);

    // Blend terrain height smoothly toward road shoulders so road edges never float or clip
    for (int gz = 0; gz < kGridRes; ++gz) {
        const float wz = -kWorldHalfExtent + static_cast<float>(gz) * kGridStep;
        for (int gx = 0; gx < kGridRes; ++gx) {
            const float wx = -kWorldHalfExtent + static_cast<float>(gx) * kGridStep;
            const std::size_t idx = static_cast<std::size_t>(gz * kGridRes + gx);
            const RoadGridCell& cell = roadGrid_[idx];
            const float rawTerrain = evalBaseTerrainHeight(wx, wz);
            if (cell.isBridge) {
                terrainHeightGrid_[idx] = rawTerrain;
            } else if (cell.distToCenter < cell.roadHalfWidth + 4.0f) {
                terrainHeightGrid_[idx] = cell.roadHeight - 0.02f;
            } else if (cell.distToCenter < cell.roadHalfWidth + 24.0f) {
                const float blend = clampf((cell.distToCenter - (cell.roadHalfWidth + 4.0f)) / 20.0f, 0.0f, 1.0f);
                const float smooth = blend * blend * (3.0f - 2.0f * blend);
                terrainHeightGrid_[idx] = lerpf(cell.roadHeight - 0.02f, rawTerrain, smooth);
            } else {
                terrainHeightGrid_[idx] = rawTerrain;
            }
        }
    }
}

GroundSample OpenWorld::sampleGround(float x, float z, float refY) const noexcept {
    GroundSample out{};
    const float fx = clampf((x + kWorldHalfExtent) / kGridStep, 0.0f, static_cast<float>(kGridRes - 2));
    const float fz = clampf((z + kWorldHalfExtent) / kGridStep, 0.0f, static_cast<float>(kGridRes - 2));
    const int gx = static_cast<int>(fx);
    const int gz = static_cast<int>(fz);
    const float tx = fx - static_cast<float>(gx);
    const float tz = fz - static_cast<float>(gz);

    const std::size_t i00 = static_cast<std::size_t>(gz * kGridRes + gx);
    const std::size_t i10 = i00 + 1;
    const std::size_t i01 = i00 + static_cast<std::size_t>(kGridRes);
    const std::size_t i11 = i01 + 1;

    const float h00 = terrainHeightGrid_[i00];
    const float h10 = terrainHeightGrid_[i10];
    const float h01 = terrainHeightGrid_[i01];
    const float h11 = terrainHeightGrid_[i11];
    const float terrainH = lerpf(lerpf(h00, h10, tx), lerpf(h01, h11, tx), tz);

    // Finite-difference normal
    const float dhdx = (lerpf(h10, h11, tz) - lerpf(h00, h01, tz)) / kGridStep;
    const float dhdz = (lerpf(h01, h11, tx) - lerpf(h00, h10, tx)) / kGridStep;
    out.normal = Matrix::Vec3{-dhdx, 1.0f, -dhdz}.normalized();
    out.height = terrainH;
    out.surface = SurfaceKind::Grass;

    const RoadGridCell& c = roadGrid_[i00];
    const float rH = lerpf(lerpf(roadGrid_[i00].roadHeight, roadGrid_[i10].roadHeight, tx),
                           lerpf(roadGrid_[i01].roadHeight, roadGrid_[i11].roadHeight, tx), tz);

    if (c.distToCenter <= c.roadHalfWidth + 0.6f) {
        if (c.isBridge) {
            // Only snap to bridge deck if vehicle is near/above bridge deck height
            if (refY >= rH - 1.8f) {
                out.height = rH;
                out.onRoad = true;
                out.onBridge = true;
                out.surface = SurfaceKind::BridgeConcrete;
                out.normal = {0.0f, 1.0f, 0.0f};
            }
        } else {
            out.height = std::max(terrainH, rH);
            out.onRoad = true;
            out.surface = SurfaceKind::Asphalt;
        }
    } else if (c.distToCenter <= c.roadHalfWidth + 3.2f && !c.isBridge) {
        out.surface = c.isCanyon ? SurfaceKind::DirtGravel : SurfaceKind::Sidewalk;
    }

    // World boundary soft ramp keep-in
    if (std::abs(x) > kWorldHalfExtent - 16.0f || std::abs(z) > kWorldHalfExtent - 16.0f) {
        out.height += 2.5f;
    }
    return out;
}

void OpenWorld::registerObstacle(const SolidObstacle& obs) {
    const std::uint32_t id = static_cast<std::uint32_t>(obstacles_.size());
    obstacles_.push_back(obs);
    const float reach = (obs.shape == SolidObstacle::Shape::Cylinder)
        ? obs.halfExtents.x
        : std::sqrt(obs.halfExtents.x * obs.halfExtents.x + obs.halfExtents.z * obs.halfExtents.z);
    const int cx0 = static_cast<int>(std::floor((obs.center.x - reach) / kSpatialCellSize));
    const int cx1 = static_cast<int>(std::floor((obs.center.x + reach) / kSpatialCellSize));
    const int cz0 = static_cast<int>(std::floor((obs.center.z - reach) / kSpatialCellSize));
    const int cz1 = static_cast<int>(std::floor((obs.center.z + reach) / kSpatialCellSize));
    for (int cz = cz0; cz <= cz1; ++cz) {
        for (int cx = cx0; cx <= cx1; ++cx) {
            obstacleSpatialGrid_[makeCellKey(cx, cz)].push_back(id);
        }
    }
}

void OpenWorld::queryObstacles(float cx, float cz, float radius, std::vector<const SolidObstacle*>& out) const {
    const int x0 = static_cast<int>(std::floor((cx - radius) / kSpatialCellSize));
    const int x1 = static_cast<int>(std::floor((cx + radius) / kSpatialCellSize));
    const int z0 = static_cast<int>(std::floor((cz - radius) / kSpatialCellSize));
    const int z1 = static_cast<int>(std::floor((cz + radius) / kSpatialCellSize));
    for (int gz = z0; gz <= z1; ++gz) {
        for (int gx = x0; gx <= x1; ++gx) {
            auto it = obstacleSpatialGrid_.find(makeCellKey(gx, gz));
            if (it == obstacleSpatialGrid_.end()) continue;
            for (std::uint32_t id : it->second) {
                const SolidObstacle* obs = &obstacles_[id];
                if (std::find(out.begin(), out.end(), obs) == out.end()) {
                    out.push_back(obs);
                }
            }
        }
    }
}

void OpenWorld::appendQuad(std::uint32_t matIdx,
                           const Matrix::Vec3& p0,
                           const Matrix::Vec3& p1,
                           const Matrix::Vec3& p2,
                           const Matrix::Vec3& p3,
                           const Matrix::Vec3& normal) {
    const float cx = (p0.x + p2.x) * 0.5f;
    const float cz = (p0.z + p2.z) * 0.5f;
    const int chunkX = static_cast<int>(std::floor(cx / 64.0f));
    const int chunkZ = static_cast<int>(std::floor(cz / 64.0f));
    CpuChunkBatch& batch = cpuChunkMap_[makeChunkKey(chunkX, chunkZ, matIdx)];
    batch.materialIdx = matIdx;
    batch.castShadows = materialDescs_[matIdx].castShadows;

    const std::uint32_t base = static_cast<std::uint32_t>(batch.geometry.vertices.size());
    const std::array<Matrix::Vec3, 4> pts{p0, p1, p2, p3};
    const std::array<Matrix::Vec2, 4> uvs{Matrix::Vec2{0,0}, Matrix::Vec2{1,0}, Matrix::Vec2{1,1}, Matrix::Vec2{0,1}};
    for (int i = 0; i < 4; ++i) {
        Matrix::Vertex3D v{};
        v.position = pts[static_cast<std::size_t>(i)];
        v.normal = normal;
        v.uv = uvs[static_cast<std::size_t>(i)];
        batch.geometry.vertices.push_back(v);
    }
    batch.geometry.indices.insert(batch.geometry.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

void OpenWorld::appendBox(std::uint32_t matIdx,
                          const Matrix::Vec3& center,
                          const Matrix::Vec3& halfExtents,
                          float yawRad,
                          bool castShadows) {
    const int chunkX = static_cast<int>(std::floor(center.x / 64.0f));
    const int chunkZ = static_cast<int>(std::floor(center.z / 64.0f));
    CpuChunkBatch& batch = cpuChunkMap_[makeChunkKey(chunkX, chunkZ, matIdx)];
    batch.materialIdx = matIdx;
    batch.castShadows = castShadows;

    const float c = std::cos(yawRad);
    const float s = std::sin(yawRad);
    auto xform = [&](float lx, float ly, float lz) -> Matrix::Vec3 {
        return {
            center.x + lx * c - lz * s,
            center.y + ly,
            center.z + lx * s + lz * c
        };
    };
    auto xformN = [&](float lx, float ly, float lz) -> Matrix::Vec3 {
        return {lx * c - lz * s, ly, lx * s + lz * c};
    };

    const float hx = halfExtents.x, hy = halfExtents.y, hz = halfExtents.z;
    const std::array<Matrix::Vec3, 8> pts{
        xform(-hx, -hy, -hz), xform( hx, -hy, -hz), xform( hx, -hy,  hz), xform(-hx, -hy,  hz),
        xform(-hx,  hy, -hz), xform( hx,  hy, -hz), xform( hx,  hy,  hz), xform(-hx,  hy,  hz),
    };
    const int faces[5][4] = {
        {7, 6, 5, 4}, // Top
        {0, 4, 5, 1}, // Back
        {1, 5, 6, 2}, // Right
        {2, 6, 7, 3}, // Front
        {3, 7, 4, 0}, // Left
    };
    const Matrix::Vec3 norms[5] = {
        {0, 1, 0}, xformN(0, 0, -1), xformN(1, 0, 0), xformN(0, 0, 1), xformN(-1, 0, 0)
    };
    for (int f = 0; f < 5; ++f) {
        const std::uint32_t base = static_cast<std::uint32_t>(batch.geometry.vertices.size());
        for (int k = 0; k < 4; ++k) {
            Matrix::Vertex3D v{};
            v.position = pts[static_cast<std::size_t>(faces[f][k])];
            v.normal = norms[f];
            v.uv = {static_cast<float>(k == 1 || k == 2), static_cast<float>(k >= 2)};
            batch.geometry.vertices.push_back(v);
        }
        batch.geometry.indices.insert(batch.geometry.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }
}

void OpenWorld::appendPrism(std::uint32_t matIdx,
                            const Matrix::Vec3& center,
                            float radius,
                            float height,
                            int sides,
                            float yawRad,
                            bool castShadows) {
    const int chunkX = static_cast<int>(std::floor(center.x / 64.0f));
    const int chunkZ = static_cast<int>(std::floor(center.z / 64.0f));
    CpuChunkBatch& batch = cpuChunkMap_[makeChunkKey(chunkX, chunkZ, matIdx)];
    batch.materialIdx = matIdx;
    batch.castShadows = castShadows;

    const float halfH = height * 0.5f;
    for (int i = 0; i < sides; ++i) {
        const float a0 = yawRad + (2.0f * kPi * static_cast<float>(i)) / static_cast<float>(sides);
        const float a1 = yawRad + (2.0f * kPi * static_cast<float>(i + 1)) / static_cast<float>(sides);
        const float am = (a0 + a1) * 0.5f;
        const Matrix::Vec3 sideN{std::cos(am), 0.0f, std::sin(am)};
        const Matrix::Vec3 b0{center.x + std::cos(a0) * radius, center.y - halfH, center.z + std::sin(a0) * radius};
        const Matrix::Vec3 b1{center.x + std::cos(a1) * radius, center.y - halfH, center.z + std::sin(a1) * radius};
        const Matrix::Vec3 t1{center.x + std::cos(a1) * radius * 0.86f, center.y + halfH, center.z + std::sin(a1) * radius * 0.86f};
        const Matrix::Vec3 t0{center.x + std::cos(a0) * radius * 0.86f, center.y + halfH, center.z + std::sin(a0) * radius * 0.86f};

        const std::uint32_t base = static_cast<std::uint32_t>(batch.geometry.vertices.size());
        for (const auto& p : {b0, b1, t1, t0}) {
            Matrix::Vertex3D v{};
            v.position = p;
            v.normal = sideN;
            batch.geometry.vertices.push_back(v);
        }
        batch.geometry.indices.insert(batch.geometry.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});

        // Top cap triangle
        const std::uint32_t capBase = static_cast<std::uint32_t>(batch.geometry.vertices.size());
        for (const auto& p : {Matrix::Vec3{center.x, center.y + halfH * 1.06f, center.z}, t0, t1}) {
            Matrix::Vertex3D v{};
            v.position = p;
            v.normal = {0.0f, 1.0f, 0.0f};
            batch.geometry.vertices.push_back(v);
        }
        batch.geometry.indices.insert(batch.geometry.indices.end(), {capBase, capBase + 1, capBase + 2});
    }
}

void OpenWorld::appendMeshTransformed(std::uint32_t matIdx,
                                      const Matrix::Mesh3DData& src,
                                      const Matrix::Mat4& xform,
                                      bool castShadows) {
    const Matrix::Vec3 worldCenter = Matrix::Math3D::transformPoint(xform, src.bounds.center());
    const int chunkX = static_cast<int>(std::floor(worldCenter.x / 64.0f));
    const int chunkZ = static_cast<int>(std::floor(worldCenter.z / 64.0f));
    CpuChunkBatch& batch = cpuChunkMap_[makeChunkKey(chunkX, chunkZ, matIdx)];
    batch.materialIdx = matIdx;
    batch.castShadows = castShadows;

    const std::uint32_t base = static_cast<std::uint32_t>(batch.geometry.vertices.size());
    batch.geometry.vertices.reserve(batch.geometry.vertices.size() + src.vertices.size());
    for (const auto& sv : src.vertices) {
        Matrix::Vertex3D dv = sv;
        dv.position = Matrix::Math3D::transformPoint(xform, sv.position);
        dv.normal = Matrix::Math3D::transformVector(xform, sv.normal).normalized();
        batch.geometry.vertices.push_back(dv);
    }
    batch.geometry.indices.reserve(batch.geometry.indices.size() + src.indices.size());
    for (std::uint32_t idx : src.indices) {
        batch.geometry.indices.push_back(base + idx);
    }
}

void OpenWorld::generateCanyonTerrainAndCliffs() {
    // 1. Vibrant low-poly terrain grid (16m tiles across [-760, 760])
    const int tileStep = 4; // 4 * 4m = 16m per terrain quad
    for (int gz = 0; gz + tileStep < kGridRes; gz += tileStep) {
        const float z0 = -kWorldHalfExtent + static_cast<float>(gz) * kGridStep;
        const float z1 = z0 + static_cast<float>(tileStep) * kGridStep;
        for (int gx = 0; gx + tileStep < kGridRes; gx += tileStep) {
            const float x0 = -kWorldHalfExtent + static_cast<float>(gx) * kGridStep;
            const float x1 = x0 + static_cast<float>(tileStep) * kGridStep;
            const float h00 = terrainHeightGrid_[static_cast<std::size_t>(gz * kGridRes + gx)];
            const float h10 = terrainHeightGrid_[static_cast<std::size_t>(gz * kGridRes + (gx + tileStep))];
            const float h11 = terrainHeightGrid_[static_cast<std::size_t>((gz + tileStep) * kGridRes + (gx + tileStep))];
            const float h01 = terrainHeightGrid_[static_cast<std::size_t>((gz + tileStep) * kGridRes + gx)];

            const Matrix::Vec3 p0{x0, h00, z0};
            const Matrix::Vec3 p1{x1, h10, z0};
            const Matrix::Vec3 p2{x1, h11, z1};
            const Matrix::Vec3 p3{x0, h01, z1};
            const Matrix::Vec3 n = Matrix::Vec3::cross(p3 - p0, p2 - p0).normalized();
            const bool isGorge = (z0 > -175.0f && z0 < -95.0f && std::abs(x0) < 95.0f);
            appendQuad(isGorge ? matWater_ : matGrass_, p0, p3, p2, p1, n.y >= 0.0f ? n : -n);
        }
    }

    // 2. Crisp road ribbons + red-and-white curbs + yellow lane markings + arched bridges!
    auto buildSplineRibbon = [&](const std::vector<RoadSplineNode>& nodes, bool closed) {
        const std::size_t count = nodes.size();
        const std::size_t segs = closed ? count : (count > 0 ? count - 1 : 0);
        for (std::size_t i = 0; i < segs; ++i) {
            const auto& a = nodes[i];
            const auto& b = nodes[(i + 1) % count];
            const float dx = b.x - a.x;
            const float dz = b.z - a.z;
            const float len = std::sqrt(dx * dx + dz * dz);
            if (len < 1e-3f) continue;
            const float nx = -dz / len;
            const float nz =  dx / len;
            const float hwA = a.halfWidth;
            const float hwB = b.halfWidth;

            // Main asphalt/concrete road surface (raised 0.04m above terrain so zero Z-fighting!)
            const Matrix::Vec3 r0{a.x - nx * hwA, a.y + 0.04f, a.z - nz * hwA};
            const Matrix::Vec3 r1{a.x + nx * hwA, a.y + 0.04f, a.z + nz * hwA};
            const Matrix::Vec3 r2{b.x + nx * hwB, b.y + 0.04f, b.z + nz * hwB};
            const Matrix::Vec3 r3{b.x - nx * hwB, b.y + 0.04f, b.z - nz * hwB};
            const Matrix::Vec3 upN = Matrix::Vec3::cross(r2 - r0, r1 - r0).normalized();
            appendQuad(a.isBridge ? matBridgeDeck_ : matAsphalt_, r0, r1, r2, r3, upN.y >= 0.0f ? upN : -upN);

            // Signature red-orange edge stripes (from ui_4.png!)
            for (float side : {-1.0f, 1.0f}) {
                const float inOffA = side * (hwA - 0.9f);
                const float outOffA = side * (hwA + 0.2f);
                const float inOffB = side * (hwB - 0.9f);
                const float outOffB = side * (hwB + 0.2f);
                const Matrix::Vec3 s0{a.x + nx * std::min(inOffA, outOffA), a.y + 0.055f, a.z + nz * std::min(inOffA, outOffA)};
                const Matrix::Vec3 s1{a.x + nx * std::max(inOffA, outOffA), a.y + 0.055f, a.z + nz * std::max(inOffA, outOffA)};
                const Matrix::Vec3 s2{b.x + nx * std::max(inOffB, outOffB), b.y + 0.055f, b.z + nz * std::max(inOffB, outOffB)};
                const Matrix::Vec3 s3{b.x + nx * std::min(inOffB, outOffB), b.y + 0.055f, b.z + nz * std::min(inOffB, outOffB)};
                appendQuad(matRedStripe_, s0, s1, s2, s3, {0.0f, 1.0f, 0.0f});
            }

            // Center dashed yellow line
            if ((i % 2) == 0) {
                const Matrix::Vec3 y0{a.x - nx * 0.16f, a.y + 0.06f, a.z - nz * 0.16f};
                const Matrix::Vec3 y1{a.x + nx * 0.16f, a.y + 0.06f, a.z + nz * 0.16f};
                const Matrix::Vec3 y2{b.x + nx * 0.16f, b.y + 0.06f, b.z + nz * 0.16f};
                const Matrix::Vec3 y3{b.x - nx * 0.16f, b.y + 0.06f, b.z - nz * 0.16f};
                appendQuad(matYellowLine_, y0, y1, y2, y3, {0.0f, 1.0f, 0.0f});
            }

            // Bridge side deck thickness + steel guardrails + collision
            if (a.isBridge) {
                const float yaw = std::atan2(dx, dz);
                for (float side : {-1.0f, 1.0f}) {
                    const Matrix::Vec3 railPos{(a.x + b.x) * 0.5f + nx * side * (hwA + 0.3f),
                                               (a.y + b.y) * 0.5f + 0.6f,
                                               (a.z + b.z) * 0.5f + nz * side * (hwA + 0.3f)};
                    appendBox(matBridgeSteel_, railPos, {0.28f, 0.65f, len * 0.52f}, yaw, true);
                    SolidObstacle guard{};
                    guard.shape = SolidObstacle::Shape::Box;
                    guard.material = SolidObstacle::Material::Guardrail;
                    guard.center = railPos;
                    guard.halfExtents = {0.35f, 0.85f, len * 0.52f};
                    guard.yawRadians = yaw;
                    guard.cosYaw = std::cos(yaw);
                    guard.sinYaw = std::sin(yaw);
                    guard.restitution = 0.35f;
                    registerObstacle(guard);
                }
            }
        }
    };

    buildSplineRibbon(mainLoopNodes_, true);
    buildSplineRibbon(crossLoopNodes_, false);

    // 3. Sculpted Terracotta/Sandstone Canyon Cliffs along Canyon Pass & Mountain Switchbacks
    for (std::size_t i = 0; i < mainLoopNodes_.size(); i += 3) {
        const auto& n = mainLoopNodes_[i];
        const auto& next = mainLoopNodes_[(i + 1) % mainLoopNodes_.size()];
        if (!n.isCanyon || n.isBridge) continue;
        const float dx = next.x - n.x;
        const float dz = next.z - n.z;
        const float len = std::max(0.01f, std::sqrt(dx * dx + dz * dz));
        const float rx = -dz / len;
        const float rz =  dx / len;

        for (float side : {-1.0f, 1.0f}) {
            const float jitter = hashFloat01(static_cast<int>(i), static_cast<int>(side * 10.0f), 11);
            const float cliffDist = n.halfWidth + 14.0f + jitter * 12.0f;
            const float cx = n.x + rx * side * cliffDist;
            const float cz = n.z + rz * side * cliffDist;
            const float radius = 8.0f + jitter * 9.0f;
            const float height = 16.0f + hashFloat01(static_cast<int>(i), static_cast<int>(side), 29) * 28.0f;
            const float groundY = sampleGround(cx, cz, 100.0f).height;
            const std::uint32_t cliffMat = (i % 2 == 0) ? matSandstone_ : matSandstoneDark_;
            appendPrism(cliffMat, {cx, groundY + height * 0.42f, cz}, radius, height, 7, jitter * 3.14f, true);

            SolidObstacle cliffObs{};
            cliffObs.shape = SolidObstacle::Shape::Cylinder;
            cliffObs.material = SolidObstacle::Material::RockCliff;
            cliffObs.center = {cx, groundY + height * 0.42f, cz};
            cliffObs.halfExtents = {radius * 0.92f, height * 0.55f, radius * 0.92f};
            cliffObs.restitution = 0.22f;
            registerObstacle(cliffObs);
        }
    }
}

void OpenWorld::generateCitiesAndProps() {
    // 1. Dense Downtown & Midtown City Blocks
    for (int gx = -210; gx <= 210; gx += 46) {
        for (int gz = -40; gz <= 240; gz += 46) {
            const float wx = static_cast<float>(gx);
            const float wz = static_cast<float>(gz);
            const GroundSample gs = sampleGround(wx, wz, 10.0f);
            if (gs.onRoad) continue;
            // Verify block doesn't overlap any road within 22m
            const int rx = static_cast<int>(clampf((wx + kWorldHalfExtent) / kGridStep, 0.0f, static_cast<float>(kGridRes - 1)));
            const int rz = static_cast<int>(clampf((wz + kWorldHalfExtent) / kGridStep, 0.0f, static_cast<float>(kGridRes - 1)));
            const RoadGridCell& cell = roadGrid_[static_cast<std::size_t>(rz * kGridRes + rx)];
            if (cell.distToCenter < cell.roadHalfWidth + 14.5f) continue;

            const float rnd = hashFloat01(gx, gz, 101);
            const float baseW = 10.0f + rnd * 5.0f;
            const float baseD = 10.0f + hashFloat01(gx, gz, 202) * 5.0f;
            const float height = 18.0f + hashFloat01(gx, gz, 303) * 52.0f;
            const std::uint32_t bMat = cityPaletteMats_[static_cast<std::size_t>(hashU32(static_cast<std::uint32_t>(gx * 17 + gz * 31)) % cityPaletteMats_.size())];

            // Sidewalk plinth
            appendBox(matSidewalk_, {wx, gs.height + 0.18f, wz}, {baseW + 2.2f, 0.20f, baseD + 2.2f}, 0.0f, false);

            // Use external KayKit building mesh if loaded, else crisp multi-tier tower!
            if (!cityBuildingMeshes_.empty() && (gx + gz) % 3 != 0) {
                const std::size_t idx = static_cast<std::size_t>(hashU32(static_cast<std::uint32_t>(gx + gz * 7)) % cityBuildingMeshes_.size());
                const auto& mesh = cityBuildingMeshes_[idx];
                const float scaleXZ = 6.5f;
                const float scaleY = 6.5f + rnd * 4.0f;
                const float yaw = static_cast<float>((hashU32(static_cast<std::uint32_t>(gx * 3 + gz)) % 4)) * (kPi * 0.5f);
                const Matrix::Mat4 xf = Matrix::Math3D::translation({wx, gs.height + 0.35f, wz}) *
                                        Matrix::Math3D::fromQuat(Matrix::Quat::fromAxisAngle({0.0f, 1.0f, 0.0f}, yaw)) *
                                        Matrix::Math3D::scale({scaleXZ, scaleY, scaleXZ});
                appendMeshTransformed(bMat, mesh, xf, true);
                const Matrix::Vec3 ext = mesh.bounds.extents();
                SolidObstacle obs{};
                obs.shape = SolidObstacle::Shape::Box;
                obs.material = SolidObstacle::Material::Building;
                obs.center = {wx, gs.height + ext.y * scaleY * 0.5f, wz};
                obs.halfExtents = {std::max(5.5f, ext.x * scaleXZ * 0.5f), std::max(8.0f, ext.y * scaleY * 0.6f), std::max(5.5f, ext.z * scaleXZ * 0.5f)};
                obs.yawRadians = yaw;
                obs.cosYaw = std::cos(yaw);
                obs.sinYaw = std::sin(yaw);
                registerObstacle(obs);
            } else {
                appendBox(bMat, {wx, gs.height + height * 0.5f, wz}, {baseW, height * 0.5f, baseD}, 0.0f, true);
                if (height > 36.0f) {
                    appendBox(matBridgeSteel_, {wx, gs.height + height + 3.5f, wz}, {baseW * 0.65f, 3.5f, baseD * 0.65f}, 0.0f, true);
                }
                SolidObstacle obs{};
                obs.shape = SolidObstacle::Shape::Box;
                obs.material = SolidObstacle::Material::Building;
                obs.center = {wx, gs.height + height * 0.5f, wz};
                obs.halfExtents = {baseW, height * 0.5f, baseD};
                obs.yawRadians = 0.0f;
                obs.cosYaw = 1.0f;
                obs.sinYaw = 0.0f;
                registerObstacle(obs);
            }
        }
    }

    // 2. Dense Roadside Stylized Trees, Bushes & Orange Wildflowers (like ui_4.png!)
    for (int gz = -560; gz <= 560; gz += 26) {
        for (int gx = -560; gx <= 560; gx += 26) {
            const float jx = (hashFloat01(gx, gz, 51) - 0.5f) * 16.0f;
            const float jz = (hashFloat01(gx, gz, 61) - 0.5f) * 16.0f;
            const float wx = static_cast<float>(gx) + jx;
            const float wz = static_cast<float>(gz) + jz;
            const int rx = static_cast<int>(clampf((wx + kWorldHalfExtent) / kGridStep, 0.0f, static_cast<float>(kGridRes - 1)));
            const int rz = static_cast<int>(clampf((wz + kWorldHalfExtent) / kGridStep, 0.0f, static_cast<float>(kGridRes - 1)));
            const RoadGridCell& cell = roadGrid_[static_cast<std::size_t>(rz * kGridRes + rx)];
            if (cell.distToCenter < cell.roadHalfWidth + 4.5f) continue;
            // Skip downtown core interior
            if (wx > -190.0f && wx < 190.0f && wz > -30.0f && wz < 220.0f) continue;

            const float dens = hashFloat01(gx, gz, 77);
            if (dens < 0.42f) continue;
            const float groundY = terrainHeightGrid_[static_cast<std::size_t>(rz * kGridRes + rx)];
            const float scale = 1.4f + dens * 1.6f;

            if (!natureTreeMeshes_.empty()) {
                const std::size_t tIdx = static_cast<std::size_t>(hashU32(static_cast<std::uint32_t>(gx * 13 + gz * 29)) % natureTreeMeshes_.size());
                const float yaw = dens * 6.28f;
                const Matrix::Mat4 xf = Matrix::Math3D::translation({wx, groundY - 0.05f, wz}) *
                                        Matrix::Math3D::fromQuat(Matrix::Quat::fromAxisAngle({0.0f, 1.0f, 0.0f}, yaw)) *
                                        Matrix::Math3D::scale({scale, scale, scale});
                appendMeshTransformed(matTreeCanopy_, natureTreeMeshes_[tIdx], xf, true);
            } else {
                appendBox(matTreeTrunk_, {wx, groundY + 1.4f, wz}, {0.35f, 1.4f, 0.35f}, 0.0f, true);
                appendPrism(matTreeCanopy_, {wx, groundY + 3.4f, wz}, 2.2f * scale * 0.5f, 2.8f, 6, dens, true);
            }

            // Orange wildflower cluster near roadside
            if (cell.distToCenter < cell.roadHalfWidth + 14.0f && dens > 0.72f) {
                appendBox(matFlowerOrange_, {wx + 1.8f, groundY + 0.18f, wz - 1.2f}, {0.55f, 0.22f, 0.55f}, dens, false);
            }

            SolidObstacle treeObs{};
            treeObs.shape = SolidObstacle::Shape::Cylinder;
            treeObs.material = SolidObstacle::Material::Tree;
            treeObs.center = {wx, groundY + 2.0f, wz};
            treeObs.halfExtents = {0.75f, 2.5f, 0.75f};
            treeObs.restitution = 0.25f;
            registerObstacle(treeObs);
        }
    }

    // 3. Stunt Ramps in Harbor Stunt Yard (x = 290..350, z = 140..220)
    appendBox(matRedStripe_, {310.0f, 1.4f, 180.0f}, {4.5f, 1.1f, 8.0f}, 0.0f, true);
    appendBox(matYellowLine_, {335.0f, 1.2f, 200.0f}, {4.5f, 0.9f, 7.0f}, 0.35f, true);

    // 4. Dynamic Collidable Props (Cones & Crates along corners)
    for (std::size_t i = 0; i < mainLoopNodes_.size(); i += 7) {
        const auto& n = mainLoopNodes_[i];
        const auto& next = mainLoopNodes_[(i + 1) % mainLoopNodes_.size()];
        const float dx = next.x - n.x;
        const float dz = next.z - n.z;
        const float len = std::max(0.01f, std::sqrt(dx * dx + dz * dz));
        const float nx = -dz / len;
        const float nz =  dx / len;
        DynamicProp prop{};
        const float side = (i % 2 == 0) ? 1.0f : -1.0f;
        prop.pos = {n.x + nx * side * (n.halfWidth - 0.6f), n.y + 0.45f, n.z + nz * side * (n.halfWidth - 0.6f)};
        prop.kind = static_cast<int>(i % 2);
        prop.radius = 0.42f;
        prop.halfHeight = 0.48f;
        dynamicProps_.push_back(prop);
    }

    // 5. Moving AI Traffic Fleet on Main Loop
    const int trafficCount = 18;
    for (int t = 0; t < trafficCount; ++t) {
        TrafficCar tc{};
        tc.variant = t % 5;
        tc.splineT = static_cast<float>(t) / static_cast<float>(trafficCount);
        tc.dirSign = (t % 2 == 0) ? 1.0f : -1.0f;
        tc.laneOffset = tc.dirSign * 3.8f;
        tc.speedMps = 12.0f + static_cast<float>(t % 4) * 2.5f;
        traffic_.push_back(tc);
    }
}

void OpenWorld::buildCpuWorldAsync(std::atomic<float>& progress, std::string& statusText, std::atomic<bool>& statusLock) {
    auto setStatus = [&](const char* txt, float p) {
        while (statusLock.exchange(true, std::memory_order_acquire)) {}
        statusText = txt;
        statusLock.store(false, std::memory_order_release);
        progress.store(p, std::memory_order_relaxed);
    };

    setStatus("LOCATING GAME ASSETS...", 0.04f);
    locateAssetsRoot();

    // Register vibrant low-poly PBR material palette
    auto addMat = [&](Matrix::Color c, float rough, float metal, float emissive, bool shadows) -> std::uint32_t {
        WorldMaterialDesc d{};
        d.material.albedoColor = c;
        d.material.roughness = rough;
        d.material.metallic = metal;
        d.material.emissiveIntensity = emissive;
        d.material.emissiveColor = c;
        d.castShadows = shadows;
        materialDescs_.push_back(d);
        return static_cast<std::uint32_t>(materialDescs_.size() - 1);
    };

    matAsphalt_      = addMat(Matrix::Color::fromRgba8(108, 114, 126), 0.85f, 0.02f, 0.0f, false);
    matRedStripe_    = addMat(Matrix::Color::fromRgba8(232, 68, 48),   0.65f, 0.02f, 0.0f, false);
    matYellowLine_   = addMat(Matrix::Color::fromRgba8(244, 214, 62),  0.58f, 0.02f, 0.0f, false);
    matWhiteLine_    = addMat(Matrix::Color::fromRgba8(244, 246, 248), 0.58f, 0.02f, 0.0f, false);
    matGrass_        = addMat(Matrix::Color::fromRgba8(74, 174, 54),   0.92f, 0.0f,  0.0f, false);
    matSandstone_    = addMat(Matrix::Color::fromRgba8(204, 128, 88),  0.88f, 0.0f,  0.0f, true);
    matSandstoneDark_= addMat(Matrix::Color::fromRgba8(174, 104, 72),  0.88f, 0.0f,  0.0f, true);
    matBridgeSteel_  = addMat(Matrix::Color::fromRgba8(218, 224, 232), 0.35f, 0.65f, 0.0f, true);
    matBridgeDeck_   = addMat(Matrix::Color::fromRgba8(184, 190, 198), 0.72f, 0.05f, 0.0f, false);
    matSidewalk_     = addMat(Matrix::Color::fromRgba8(204, 206, 210), 0.82f, 0.0f,  0.0f, false);
    matTreeCanopy_   = addMat(Matrix::Color::fromRgba8(84, 178, 56),   0.82f, 0.0f,  0.0f, true);
    matTreeTrunk_    = addMat(Matrix::Color::fromRgba8(102, 72, 48),   0.90f, 0.0f,  0.0f, true);
    matFlowerOrange_ = addMat(Matrix::Color::fromRgba8(246, 124, 38),  0.70f, 0.0f,  0.0f, false);
    matConeOrange_   = addMat(Matrix::Color::fromRgba8(248, 118, 28),  0.48f, 0.0f,  0.0f, true);
    matCrateWood_    = addMat(Matrix::Color::fromRgba8(194, 142, 82),  0.82f, 0.0f,  0.0f, true);
    matGuardrail_    = addMat(Matrix::Color::fromRgba8(220, 224, 230), 0.40f, 0.60f, 0.0f, true);
    matWater_        = addMat(Matrix::Color::fromRgba8(64, 172, 228),  0.18f, 0.15f, 0.0f, false);

    cityPaletteMats_ = {
        addMat(Matrix::Color::fromRgba8(236, 228, 212), 0.74f, 0.05f, 0.0f, true),
        addMat(Matrix::Color::fromRgba8(222, 160, 128), 0.78f, 0.02f, 0.0f, true),
        addMat(Matrix::Color::fromRgba8(178, 210, 232), 0.35f, 0.40f, 0.0f, true),
        addMat(Matrix::Color::fromRgba8(242, 222, 126), 0.68f, 0.05f, 0.0f, true),
        addMat(Matrix::Color::fromRgba8(202, 208, 218), 0.55f, 0.25f, 0.0f, true),
    };

    setStatus("LOADING VEHICLE CHASSIS & INTERIORS...", 0.12f);
    loadVehicleCpus(progress);

    setStatus("SCULPTING CURVY CANYON ROADS...", 0.45f);
    generateRoadNetwork();
    bakeRoadHeightGrid();

    setStatus("BUILDING CANYON CLIFFS & BRIDGES...", 0.65f);
    generateCanyonTerrainAndCliffs();

    setStatus("ASSEMBLING CITIES, TREES & COLLIDERS...", 0.84f);
    generateCitiesAndProps();

    for (auto& kv : cpuChunkMap_) {
        kv.second.geometry.recomputeBounds();
    }
    setStatus("FINALIZING PHYSICS SPATIAL GRID...", 1.0f);
}

Matrix::Result<void> OpenWorld::uploadToGpu(Matrix::Renderer3D& renderer) {
    gpuMaterials_.clear();
    gpuMaterials_.reserve(materialDescs_.size());
    for (const auto& desc : materialDescs_) {
        Matrix::Material3D m = desc.material;
        m.albedoTexture = renderer.whiteTexture();
        m.normalTexture = renderer.flatNormalTexture();
        gpuMaterials_.push_back(m);
    }

    gpuChunks_.clear();
    gpuChunks_.reserve(cpuChunkMap_.size());
    for (const auto& kv : cpuChunkMap_) {
        if (kv.second.geometry.vertices.empty() || kv.second.geometry.indices.empty()) continue;
        auto meshRes = renderer.createMesh(kv.second.geometry);
        if (!meshRes.isOk()) {
            return Matrix::Result<void>::err(meshRes.error());
        }
        GpuChunkBatch gb{};
        gb.mesh = meshRes.value();
        gb.materialIdx = kv.second.materialIdx;
        gb.bounds = kv.second.geometry.bounds;
        gb.castShadows = kv.second.castShadows;
        gpuChunks_.push_back(gb);
    }
    cpuChunkMap_.clear();

    // Upload 5 player cars
    auto uploadPart = [&](const CarSubPartCpu& src, CarSubPartGpu& dst) -> Matrix::Result<void> {
        auto meshRes = renderer.createMesh(src.geometry);
        if (!meshRes.isOk()) return Matrix::Result<void>::err(meshRes.error());
        dst.mesh = meshRes.value();
        dst.nodeTransform = src.nodeTransform;
        dst.nodeName = src.nodeName;
        dst.material.albedoColor = src.baseColor;
        dst.material.emissiveColor = Matrix::Color::black();
        dst.material.emissiveIntensity = 0.0f;
        dst.material.metallic = src.metallic;
        dst.material.roughness = src.roughness;
        dst.material.clearcoat = 0.75f;
        dst.material.albedoTexture = renderer.whiteTexture();
        dst.material.normalTexture = renderer.flatNormalTexture();
        if (!src.embeddedTex.empty()) {
            auto img = Matrix::ImageLoader::loadFromMemory(src.embeddedTex.data(), src.embeddedTex.size());
            if (img.isOk() && !img.value().rgbaPixels.empty()) {
                auto tex = renderer.createTextureFromRgba(img.value().width, img.value().height, img.value().rgbaPixels.data());
                if (tex.isOk()) {
                    dst.material.albedoTexture = tex.value();
                }
            }
        } else if (!src.externalTexPath.empty()) {
            auto tex = renderer.loadTextureFromFile(src.externalTexPath, Matrix::RHI::FilterMode::Linear);
            if (tex.isOk()) {
                dst.material.albedoTexture = tex.value();
            }
        }
        return Matrix::Result<void>::ok();
    };

    for (std::size_t c = 0; c < 5; ++c) {
        auto& cpu = carCpus_[c];
        auto& gpu = carGpus_[c];
        gpu.wheelHubs = cpu.wheelHubs;
        for (const auto& p : cpu.chassisParts) {
            CarSubPartGpu gp{};
            if (uploadPart(p, gp).isOk()) gpu.chassisParts.push_back(gp);
        }
        for (int w = 0; w < 4; ++w) {
            gpu.wheelValid[w] = cpu.wheelValid[w];
            if (cpu.wheelValid[w]) {
                (void)uploadPart(cpu.wheelParts[static_cast<std::size_t>(w)], gpu.wheelParts[static_cast<std::size_t>(w)]);
            }
        }
        for (const auto& p : cpu.interiorParts) {
            CarSubPartGpu gp{};
            if (uploadPart(p, gp).isOk()) gpu.interiorParts.push_back(gp);
        }
    }

    return Matrix::Result<void>::ok();
}

void OpenWorld::emitCrashSparks(const CrashImpulseEvent& ev) {
    const int count = static_cast<int>(clampf(ev.speedDeltaMps * 1.4f, 6.0f, 24.0f));
    for (int i = 0; i < count; ++i) {
        WorldParticle p{};
        p.pos = ev.worldPos;
        const float rx = (hashFloat01(i, static_cast<int>(ev.worldPos.x * 10.0f), 91) - 0.5f) * 8.0f;
        const float ry = 2.0f + hashFloat01(i, static_cast<int>(ev.worldPos.z * 10.0f), 92) * 6.0f;
        const float rz = (hashFloat01(i, static_cast<int>(ev.worldPos.y * 10.0f), 93) - 0.5f) * 8.0f;
        p.vel = ev.normal * (3.0f + ev.speedDeltaMps * 0.25f) + Matrix::Vec3{rx, ry, rz};
        p.color = (i % 3 == 0) ? Matrix::Color::fromRgba8(255, 224, 92) : Matrix::Color::fromRgba8(255, 148, 46);
        p.size = 0.14f;
        p.maxAge = 0.45f;
        particles_.push_back(p);
    }
}

void OpenWorld::updateDynamicWorld(float dt, const VehicleTelemetry& player) {
    // 1. Update AI traffic along main loop
    const std::size_t nNodes = mainLoopNodes_.size();
    if (nNodes >= 4) {
        for (auto& tc : traffic_) {
            tc.splineT += tc.dirSign * (tc.speedMps * dt) / 2800.0f;
            while (tc.splineT >= 1.0f) tc.splineT -= 1.0f;
            while (tc.splineT < 0.0f) tc.splineT += 1.0f;

            const float fIdx = tc.splineT * static_cast<float>(nNodes);
            const std::size_t i0 = static_cast<std::size_t>(fIdx) % nNodes;
            const std::size_t i1 = (i0 + 1) % nNodes;
            const float frac = fIdx - std::floor(fIdx);

            const auto& a = mainLoopNodes_[i0];
            const auto& b = mainLoopNodes_[i1];
            const float dx = b.x - a.x;
            const float dz = b.z - a.z;
            const float len = std::max(0.01f, std::sqrt(dx * dx + dz * dz));
            const float nx = -dz / len;
            const float nz =  dx / len;

            tc.pos = {lerpf(a.x, b.x, frac) + nx * tc.laneOffset,
                      lerpf(a.y, b.y, frac) + 0.05f,
                      lerpf(a.z, b.z, frac) + nz * tc.laneOffset};
            tc.yawRad = std::atan2(dx * tc.dirSign, dz * tc.dirSign);
            tc.wheelSpin += (tc.speedMps / 0.34f) * dt;
        }
    }

    // 2. Update knocked dynamic props
    for (auto& prop : dynamicProps_) {
        if (!prop.awake) continue;
        prop.vel.y -= 9.81f * dt;
        prop.pos += prop.vel * dt;
        const GroundSample gs = sampleGround(prop.pos.x, prop.pos.z, prop.pos.y);
        if (prop.pos.y < gs.height + prop.halfHeight) {
            prop.pos.y = gs.height + prop.halfHeight;
            prop.vel.y = -prop.vel.y * 0.35f;
            prop.vel.x *= 0.85f;
            prop.vel.z *= 0.85f;
            prop.angVel *= 0.85f;
            if (prop.vel.lengthSq() < 0.08f) {
                prop.awake = false;
                prop.vel = {};
                prop.angVel = {};
            }
        }
    }

    // 3. Tire smoke on high slip
    if (player.maxTireSlip > 0.48f && particles_.size() < 260) {
        for (int w = 2; w < 4; ++w) {
            if (player.wheels[w].grounded && player.wheels[w].slipIntensity > 0.45f) {
                WorldParticle smoke{};
                smoke.pos = player.wheels[w].worldContactPoint + Matrix::Vec3{0.0f, 0.16f, 0.0f};
                smoke.vel = {0.0f, 0.9f, 0.0f};
                smoke.color = Matrix::Color::fromRgba8(236, 236, 238, 175);
                smoke.size = 0.48f;
                smoke.maxAge = 0.65f;
                particles_.push_back(smoke);
            }
        }
    }

    // 4. Advance & expire particles
    for (std::size_t i = 0; i < particles_.size();) {
        auto& p = particles_[i];
        p.age += dt;
        if (p.age >= p.maxAge) {
            particles_[i] = particles_.back();
            particles_.pop_back();
            continue;
        }
        p.pos += p.vel * dt;
        p.vel *= 0.96f;
        ++i;
    }
}

void OpenWorld::renderWorld(Matrix::Renderer3D& renderer,
                            const Matrix::Camera3D& camera,
                            const BeamVehicleSim& playerVehicle,
                            int activeCarIdx,
                            bool hoodOrBumperCam,
                            float worldTime,
                            float renderAlpha) {
    // Vibrant stylized daylight Car-Game-Background atmosphere!
    Matrix::Environment3D env{};
    env.skyZenithColor = Matrix::Color::fromRgba8(32, 144, 236);
    env.skyHorizonColor = Matrix::Color::fromRgba8(148, 214, 248);
    env.fogColor = Matrix::Color::fromRgba8(148, 210, 242);
    env.fogDensity = 0.00032f;
    env.ambientIntensity = 0.34f;
    env.timeSeconds = worldTime;
    env.cloudCoverage = 0.38f;
    env.enableSkyDome = true;
    renderer.setEnvironment(env);

    Matrix::DirectionalLight3D sun{};
    sun.direction = Matrix::Vec3{-0.42f, -0.82f, 0.38f}.normalized();
    sun.color = Matrix::Color::fromRgba8(255, 246, 224);
    sun.intensity = 1.75f;
    sun.castShadows = true;
    sun.shadowOrthoRadius = 85.0f;
    renderer.setSunLight(sun);

    renderer.beginPass(camera);

    // 1. Frustum / distance-culled static chunks
    const Matrix::Vec3 camPos = camera.position;
    const Matrix::Vec3 camFwd = camera.forward();
    for (const auto& chunk : gpuChunks_) {
        const Matrix::Vec3 center = chunk.bounds.center();
        const float r = chunk.bounds.extents().length();
        const Matrix::Vec3 toChunk = center - camPos;
        const float distSq = toChunk.lengthSq();
        if (distSq > 760.0f * 760.0f) continue;
        if (distSq > (r + 35.0f) * (r + 35.0f)) {
            if (Matrix::Vec3::dot(toChunk, camFwd) < -r - 20.0f) {
                continue;
            }
        }
        Matrix::MeshDrawDesc draw{};
        draw.mesh = chunk.mesh;
        draw.material = gpuMaterials_[chunk.materialIdx];
        draw.castShadows = chunk.castShadows;
        renderer.submitMesh(draw);
    }

    // 2. Dynamic Props
    for (const auto& prop : dynamicProps_) {
        if ((prop.pos - camPos).lengthSq() > 260.0f * 260.0f) continue;
        Matrix::MeshDrawDesc draw{};
        draw.mesh = (prop.kind == 0) ? renderer.cylinderMesh() : renderer.cubeMesh();
        draw.material = gpuMaterials_[(prop.kind == 0) ? matConeOrange_ : matCrateWood_];
        draw.model = Matrix::Math3D::translation(prop.pos) *
                     Matrix::Math3D::scale({prop.radius, prop.halfHeight * 2.0f, prop.radius});
        draw.castShadows = true;
        renderer.submitMesh(draw);
    }

    // 3. AI Traffic Cars
    for (const auto& tc : traffic_) {
        if ((tc.pos - camPos).lengthSq() > 360.0f * 360.0f) continue;
        const auto& carGpu = carGpus_[static_cast<std::size_t>(tc.variant % 5)];
        const Matrix::Mat4 carM = Matrix::Math3D::translation(tc.pos) *
                                  Matrix::Math3D::fromQuat(Matrix::Quat::fromAxisAngle({0.0f, 1.0f, 0.0f}, tc.yawRad));
        for (const auto& part : carGpu.chassisParts) {
            Matrix::MeshDrawDesc draw{};
            draw.mesh = part.mesh;
            draw.material = part.material;
            draw.model = carM * part.nodeTransform;
            renderer.submitMesh(draw);
        }
        for (int w = 0; w < 4; ++w) {
            if (!carGpu.wheelValid[w]) continue;
            const auto& wp = carGpu.wheelParts[static_cast<std::size_t>(w)];
            Matrix::MeshDrawDesc draw{};
            draw.mesh = wp.mesh;
            draw.material = wp.material;
            draw.model = carM * Matrix::Math3D::translation(carGpu.wheelHubs[static_cast<std::size_t>(w)]) *
                         Matrix::Math3D::fromQuat(Matrix::Quat::fromEulerRadians({tc.wheelSpin, 0.0f, 0.0f}));
            renderer.submitMesh(draw);
        }
    }

    // 4. Player Car with real BeamNG-style suspension travel, wheel spin/steer, & structural deformation!
    const VehicleTelemetry& tel = playerVehicle.telemetry();
    const Matrix::Vec3 pPos = playerVehicle.renderPosition(renderAlpha);
    const Matrix::Quat pRot = playerVehicle.renderRotation(renderAlpha);
    const Matrix::Mat4 pRotMat = Matrix::Math3D::fromQuat(pRot);
    const Matrix::Mat4 pWorld = Matrix::Math3D::translation(pPos) * pRotMat;

    const auto& activeCar = carGpus_[static_cast<std::size_t>(std::clamp(activeCarIdx, 0, 4))];
    for (const auto& part : activeCar.chassisParts) {
        // Apply subtle local deformation based on zone damage
        const Matrix::Vec3 localCenter = Matrix::Math3D::transformPoint(part.nodeTransform, {0.0f, 0.0f, 0.0f});
        float dmg = 0.0f;
        if (localCenter.z > 0.5f) {
            dmg = (localCenter.x < -0.2f) ? tel.zoneDamage[0] : (localCenter.x > 0.2f ? tel.zoneDamage[2] : tel.zoneDamage[1]);
        } else if (localCenter.z < -0.5f) {
            dmg = (localCenter.x < 0.0f) ? tel.zoneDamage[5] : tel.zoneDamage[6];
        } else {
            dmg = (localCenter.x < 0.0f) ? tel.zoneDamage[3] : tel.zoneDamage[4];
        }
        const Matrix::Mat4 deform = (dmg > 0.01f)
            ? Matrix::Math3D::translation({-localCenter.x * dmg * 0.14f, -dmg * 0.08f, -localCenter.z * dmg * 0.12f})
            : Matrix::Mat4::identity();
        Matrix::MeshDrawDesc draw{};
        draw.mesh = part.mesh;
        draw.material = part.material;
        draw.model = pWorld * deform * part.nodeTransform;
        draw.castShadows = true;
        renderer.submitMesh(draw);
    }

    if (hoodOrBumperCam) {
        for (const auto& part : activeCar.interiorParts) {
            Matrix::MeshDrawDesc draw{};
            draw.mesh = part.mesh;
            draw.material = part.material;
            draw.model = pWorld * part.nodeTransform;
            draw.castShadows = false;
            renderer.submitMesh(draw);
        }
    }

    for (int w = 0; w < 4; ++w) {
        if (!activeCar.wheelValid[w]) continue;
        const auto& wp = activeCar.wheelParts[static_cast<std::size_t>(w)];
        const WheelState& ws = tel.wheels[static_cast<std::size_t>(w)];
        const float suspLift = (ws.compression - 0.45f) * 0.14f;
        const Matrix::Vec3 hub = activeCar.wheelHubs[static_cast<std::size_t>(w)] + Matrix::Vec3{0.0f, suspLift, 0.0f};
        const Matrix::Mat4 wheelDyn =
            Matrix::Math3D::translation(hub) *
            Matrix::Math3D::fromQuat(Matrix::Quat::fromEulerRadians({ws.spinAngleRad, ws.visualSteerRad, ws.camberDamageRad}));
        Matrix::MeshDrawDesc draw{};
        draw.mesh = wp.mesh;
        draw.material = wp.material;
        draw.model = pWorld * wheelDyn;
        draw.castShadows = true;
        renderer.submitMesh(draw);
    }

    // 5. Particles (tire smoke & crash sparks)
    for (const auto& p : particles_) {
        const float life = 1.0f - (p.age / p.maxAge);
        Matrix::Material3D mat{};
        mat.albedoColor = p.color;
        mat.emissiveColor = p.color;
        mat.emissiveIntensity = 0.6f;
        mat.albedoTexture = renderer.whiteTexture();
        mat.normalTexture = renderer.flatNormalTexture();
        Matrix::MeshDrawDesc draw{};
        draw.mesh = renderer.cubeMesh();
        draw.material = mat;
        const float sz = p.size * (0.4f + life * 0.8f);
        draw.model = Matrix::Math3D::translation(p.pos) * Matrix::Math3D::scale({sz, sz, sz});
        draw.castShadows = false;
        renderer.submitMesh(draw);
    }

    (void)renderer.endPass();
}

std::string OpenWorld::districtNameAt(Matrix::Vec3 pos) const noexcept {
    if (pos.z < -95.0f) return "CANYON PASS";
    if (pos.x > -210.0f && pos.x < 210.0f && pos.z >= -95.0f && pos.z <= 245.0f) return "DOWNTOWN CORE";
    if (pos.x >= 210.0f && pos.z <= 340.0f) return "HARBOR STUNT YARD";
    if (pos.z > 340.0f) return "HIGH RIDGE SWITCHBACKS";
    return "WEST COASTAL HIGHWAY";
}

Matrix::Vec3 OpenWorld::nearestRoadRespawn(Matrix::Vec3 pos, float& outYaw) const noexcept {
    float bestDist = 1e9f;
    std::size_t bestIdx = 0;
    for (std::size_t i = 0; i < mainLoopNodes_.size(); ++i) {
        const float dx = mainLoopNodes_[i].x - pos.x;
        const float dz = mainLoopNodes_[i].z - pos.z;
        const float d2 = dx * dx + dz * dz;
        if (d2 < bestDist) {
            bestDist = d2;
            bestIdx = i;
        }
    }
    const auto& cur = mainLoopNodes_[bestIdx];
    const auto& nxt = mainLoopNodes_[(bestIdx + 1) % mainLoopNodes_.size()];
    outYaw = std::atan2(nxt.x - cur.x, nxt.z - cur.z);
    return {cur.x, cur.y + 1.1f, cur.z};
}

} // namespace PolygonDrive
