#include "matrix/scene/scene.hpp"
#include "matrix/core/asset_pack.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace Matrix {

namespace {

constexpr std::uint32_t kBinaryMagic = 0x4253584Du; // "MXSB"
constexpr std::size_t kMaxSceneBytes = 32u * 1024u * 1024u;

void writeU32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 16u) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 24u) & 0xFFu));
}

void writeF32(std::vector<std::uint8_t>& out, float f) {
    std::uint32_t u = 0;
    std::memcpy(&u, &f, sizeof(u));
    writeU32(out, u);
}

void writeString(std::vector<std::uint8_t>& out, const std::string& s) {
    writeU32(out, static_cast<std::uint32_t>(s.size()));
    out.insert(out.end(), s.begin(), s.end());
}

bool readU32(const std::uint8_t* data, std::size_t size, std::size_t& pos, std::uint32_t& out) {
    if (pos + 4 > size) {
        return false;
    }
    out = static_cast<std::uint32_t>(data[pos]) |
          (static_cast<std::uint32_t>(data[pos + 1]) << 8u) |
          (static_cast<std::uint32_t>(data[pos + 2]) << 16u) |
          (static_cast<std::uint32_t>(data[pos + 3]) << 24u);
    pos += 4;
    return true;
}

bool readF32(const std::uint8_t* data, std::size_t size, std::size_t& pos, float& out) {
    std::uint32_t u = 0;
    if (!readU32(data, size, pos, u)) {
        return false;
    }
    std::memcpy(&out, &u, sizeof(out));
    return true;
}

bool readString(const std::uint8_t* data, std::size_t size, std::size_t& pos, std::string& out) {
    std::uint32_t len = 0;
    if (!readU32(data, size, pos, len) || len > 65536u || pos + len > size) {
        return false;
    }
    out.assign(reinterpret_cast<const char*>(data + pos), len);
    pos += len;
    return true;
}

std::string escapeQuoted(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        if (ch == '\\') out.append("\\\\");
        else if (ch == '"') out.append("\\\"");
        else if (ch == '\n') out.append("\\n");
        else if (ch == '\r') {}
        else out.push_back(ch);
    }
    return out;
}

bool parseQuotedAfter(std::string_view line, std::size_t quoteStart, std::string& out, std::size_t& afterQuote) {
    out.clear();
    std::size_t i = quoteStart + 1;
    while (i < line.size()) {
        const char ch = line[i];
        if (ch == '\\' && i + 1 < line.size()) {
            const char next = line[i + 1];
            if (next == 'n') out.push_back('\n');
            else out.push_back(next);
            i += 2;
            continue;
        }
        if (ch == '"') {
            afterQuote = i + 1;
            return true;
        }
        out.push_back(ch);
        ++i;
    }
    return false;
}

std::size_t findAttributeKey(std::string_view text, std::string_view key) {
    std::size_t pos = 0;
    while ((pos = text.find(key, pos)) != std::string_view::npos) {
        if (pos == 0 || text[pos - 1] == ' ' || text[pos - 1] == '\t') {
            return pos;
        }
        ++pos;
    }
    return std::string_view::npos;
}

} // namespace

std::pair<std::int32_t, std::int32_t> WorldPartition::cellForPosition(Vec2 pos) const noexcept {
    const float inv = 1.0f / std::max(1.0f, cellSize_);
    return {static_cast<std::int32_t>(std::floor(pos.x * inv)),
            static_cast<std::int32_t>(std::floor(pos.y * inv))};
}

std::uint64_t WorldPartition::packCell(std::int32_t cx, std::int32_t cy) noexcept {
    return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(cx)) << 32u) |
           static_cast<std::uint64_t>(static_cast<std::uint32_t>(cy));
}

void WorldPartition::assignEntity(ECS::EntityId entity, Vec2 pos) {
    const auto [cx, cy] = cellForPosition(pos);
    const std::uint64_t key = packCell(cx, cy);
    auto& cell = cells_[key];
    cell.cellX = cx;
    cell.cellY = cy;
    cell.loaded = true;
    cell.entities.push_back(entity);
}

std::vector<std::pair<std::int32_t, std::int32_t>> WorldPartition::activeCellsAround(
    Vec2 center, float radius) const {
    const auto [minX, minY] = cellForPosition({center.x - radius, center.y - radius});
    const auto [maxX, maxY] = cellForPosition({center.x + radius, center.y + radius});
    std::vector<std::pair<std::int32_t, std::int32_t>> out;
    for (std::int32_t y = minY; y <= maxY; ++y) {
        for (std::int32_t x = minX; x <= maxX; ++x) {
            if (cells_.find(packCell(x, y)) != cells_.end()) {
                out.emplace_back(x, y);
            }
        }
    }
    return out;
}

Scene::Scene(std::string name) : name_(std::move(name)) {}

Scene::~Scene() {
    clearTextureCache();
    clearCache3D();
}

void Scene::clearTextureCache() noexcept {
    if (cachedRenderer_ != nullptr && cachedRendererAlive_ && *cachedRendererAlive_) {
        for (auto& [path, tex] : textureCache_) {
            (void)path;
            cachedRenderer_->destroyTexture(tex);
        }
    }
    textureCache_.clear();
    failedTextures_.clear();
    cachedRenderer_ = nullptr;
    cachedRendererAlive_.reset();
}

void Scene::clearCache3D() noexcept {
    if (cachedRenderer3D_ != nullptr && cachedRenderer3DAlive_ && *cachedRenderer3DAlive_) {
        for (auto& [path, tex] : textureCache3D_) {
            (void)path;
            cachedRenderer3D_->destroyTexture(tex);
        }
        for (auto& [path, mesh] : meshCache3D_) {
            (void)path;
            cachedRenderer3D_->destroyMesh(mesh);
        }
        for (auto& [path, asset] : glbCache3D_) {
            (void)path;
            for (auto& sub : asset.submeshes) {
                cachedRenderer3D_->destroyMesh(sub.mesh);
            }
            for (auto& tex : asset.ownedTextures) {
                cachedRenderer3D_->destroyTexture(tex);
            }
        }
    }
    textureCache3D_.clear();
    failedTextures3D_.clear();
    meshCache3D_.clear();
    glbCache3D_.clear();
    failedMeshes3D_.clear();
    cachedRenderer3D_ = nullptr;
    cachedRenderer3DAlive_.reset();
}

ECS::EntityId Scene::createEntity(std::string name, ECS::EntityId parent) {
    ECS::EntityId e = world_.createEntity();
    world_.add<ECS::NameComponent>(e, ECS::NameComponent{std::move(name)});
    world_.add<ECS::Transform2D>(e, ECS::Transform2D{});
    world_.add<ECS::Hierarchy>(e, ECS::Hierarchy{});
    if (!parent.isNull() && world_.isAlive(parent)) {
        (void)setParent(e, parent);
    }
    return e;
}

void Scene::detachFromParent(ECS::EntityId child) {
    auto* ch = world_.tryGet<ECS::Hierarchy>(child);
    if (ch == nullptr || ch->parent.isNull()) {
        return;
    }
    if (auto* parentH = world_.tryGet<ECS::Hierarchy>(ch->parent)) {
        if (parentH->firstChild == child) {
            parentH->firstChild = ch->nextSibling;
        }
    }
    if (!ch->prevSibling.isNull()) {
        if (auto* prevH = world_.tryGet<ECS::Hierarchy>(ch->prevSibling)) {
            prevH->nextSibling = ch->nextSibling;
        }
    }
    if (!ch->nextSibling.isNull()) {
        if (auto* nextH = world_.tryGet<ECS::Hierarchy>(ch->nextSibling)) {
            nextH->prevSibling = ch->prevSibling;
        }
    }
    ch->parent = ECS::EntityId::null();
    ch->prevSibling = ECS::EntityId::null();
    ch->nextSibling = ECS::EntityId::null();
}

bool Scene::isAncestor(ECS::EntityId potentialAncestor, ECS::EntityId node) const {
    ECS::EntityId cur = node;
    while (!cur.isNull()) {
        if (cur == potentialAncestor) {
            return true;
        }
        const auto* h = world_.tryGet<ECS::Hierarchy>(cur);
        cur = h ? h->parent : ECS::EntityId::null();
    }
    return false;
}

Result<void> Scene::setParent(ECS::EntityId child, ECS::EntityId newParent) {
    if (!world_.isAlive(child)) {
        return Result<void>::err(ErrorCode::InvalidArgument, "Child entity is not alive");
    }
    if (!newParent.isNull() && !world_.isAlive(newParent)) {
        return Result<void>::err(ErrorCode::InvalidArgument, "Parent entity is not alive");
    }
    if (child == newParent || (!newParent.isNull() && isAncestor(child, newParent))) {
        return Result<void>::err(ErrorCode::InvalidArgument, "Cyclic parent hierarchy rejected");
    }

    detachFromParent(child);
    if (newParent.isNull()) {
        return Result<void>::ok();
    }

    auto* ch = world_.tryGet<ECS::Hierarchy>(child);
    auto* ph = world_.tryGet<ECS::Hierarchy>(newParent);
    if (ch == nullptr || ph == nullptr) {
        return Result<void>::err(ErrorCode::InvalidState, "Entity missing Hierarchy component");
    }

    ch->parent = newParent;
    ch->nextSibling = ph->firstChild;
    ch->prevSibling = ECS::EntityId::null();
    if (!ph->firstChild.isNull()) {
        if (auto* oldFirst = world_.tryGet<ECS::Hierarchy>(ph->firstChild)) {
            oldFirst->prevSibling = child;
        }
    }
    ph->firstChild = child;
    return Result<void>::ok();
}

void Scene::destroyEntityRecursive(ECS::EntityId entity) {
    if (!world_.isAlive(entity)) {
        return;
    }
    const auto children = childrenOf(entity);
    for (ECS::EntityId c : children) {
        destroyEntityRecursive(c);
    }
    detachFromParent(entity);
    world_.destroyEntity(entity);
}

ECS::EntityId Scene::findByName(std::string_view name) const {
    ECS::EntityId found = ECS::EntityId::null();
    const_cast<ECS::World&>(world_).each<ECS::NameComponent>(
        [&](ECS::EntityId e, const ECS::NameComponent& nc) {
            if (found.isNull() && nc.name == name) {
                found = e;
            }
        });
    return found;
}

std::vector<ECS::EntityId> Scene::childrenOf(ECS::EntityId parent) const {
    std::vector<ECS::EntityId> out;
    const auto* ph = world_.tryGet<ECS::Hierarchy>(parent);
    if (ph == nullptr) {
        return out;
    }
    ECS::EntityId cur = ph->firstChild;
    while (!cur.isNull()) {
        out.push_back(cur);
        const auto* ch = world_.tryGet<ECS::Hierarchy>(cur);
        cur = ch ? ch->nextSibling : ECS::EntityId::null();
    }
    return out;
}

void Scene::updateTransformRecursive(ECS::EntityId entity, const ECS::Transform2D* parentWorld) {
    auto* tr = world_.tryGet<ECS::Transform2D>(entity);
    if (tr == nullptr) {
        return;
    }
    if (parentWorld == nullptr) {
        tr->worldPosition = tr->position;
        tr->worldRotationRadians = tr->rotationRadians;
        tr->worldScale = tr->scale;
    } else {
        const float c = std::cos(parentWorld->worldRotationRadians);
        const float s = std::sin(parentWorld->worldRotationRadians);
        const float sx = tr->position.x * parentWorld->worldScale.x;
        const float sy = tr->position.y * parentWorld->worldScale.y;
        tr->worldPosition = {
            parentWorld->worldPosition.x + (sx * c - sy * s),
            parentWorld->worldPosition.y + (sx * s + sy * c),
        };
        tr->worldRotationRadians = parentWorld->worldRotationRadians + tr->rotationRadians;
        tr->worldScale = {
            parentWorld->worldScale.x * tr->scale.x,
            parentWorld->worldScale.y * tr->scale.y,
        };
    }

    const auto* h = world_.tryGet<ECS::Hierarchy>(entity);
    if (h != nullptr) {
        ECS::EntityId child = h->firstChild;
        while (!child.isNull()) {
            updateTransformRecursive(child, tr);
            const auto* ch = world_.tryGet<ECS::Hierarchy>(child);
            child = ch ? ch->nextSibling : ECS::EntityId::null();
        }
    }
}

void Scene::updateTransform3DRecursive(ECS::EntityId entity, const ECS::Transform3D* parentWorld) {
    auto* tr = world_.tryGet<ECS::Transform3D>(entity);
    const ECS::Transform3D* nextParent = parentWorld;
    if (tr != nullptr) {
        if (parentWorld == nullptr) {
            tr->worldPosition = tr->position;
            tr->worldRotation = tr->rotation.normalized();
            tr->worldScale = tr->scale;
        } else {
            const Vec3 scaled{
                tr->position.x * parentWorld->worldScale.x,
                tr->position.y * parentWorld->worldScale.y,
                tr->position.z * parentWorld->worldScale.z,
            };
            tr->worldPosition = parentWorld->worldPosition + parentWorld->worldRotation.rotate(scaled);
            tr->worldRotation = (parentWorld->worldRotation * tr->rotation).normalized();
            tr->worldScale = {
                parentWorld->worldScale.x * tr->scale.x,
                parentWorld->worldScale.y * tr->scale.y,
                parentWorld->worldScale.z * tr->scale.z,
            };
        }
        tr->worldMatrix = Math3D::trs(tr->worldPosition, tr->worldRotation, tr->worldScale);
        nextParent = tr;
    }

    const auto* h = world_.tryGet<ECS::Hierarchy>(entity);
    if (h != nullptr) {
        ECS::EntityId child = h->firstChild;
        while (!child.isNull()) {
            updateTransform3DRecursive(child, nextParent);
            const auto* ch = world_.tryGet<ECS::Hierarchy>(child);
            child = ch ? ch->nextSibling : ECS::EntityId::null();
        }
    }
}

void Scene::updateTransforms() {
    transformRootsScratch_.clear();
    world_.each<ECS::Hierarchy>([&](ECS::EntityId e, const ECS::Hierarchy& h) {
        if (h.parent.isNull()) {
            transformRootsScratch_.push_back(e);
        }
    });
    for (ECS::EntityId r : transformRootsScratch_) {
        if (world_.tryGet<ECS::Transform2D>(r) != nullptr) {
            updateTransformRecursive(r, nullptr);
        }
        updateTransform3DRecursive(r, nullptr);
    }
}

void Scene::updateAnimations(float dtSeconds) {
    world_.each<ECS::Animator3DComponent>(
        [&](ECS::EntityId, ECS::Animator3DComponent& anim) {
            if (anim.skeleton.isEmpty()) {
                return;
            }
            std::vector<Mat4> localPose;
            if (anim.playing && !anim.clips.empty()) {
                const std::uint32_t clipIdx = std::min<std::uint32_t>(
                    anim.activeClipIndex,
                    static_cast<std::uint32_t>(anim.clips.size() - 1u));
                const auto& clip = anim.clips[clipIdx];
                anim.currentTime += dtSeconds * anim.speed;
                if (clip.durationSeconds > 0.0f) {
                    if (anim.loop) {
                        anim.currentTime = std::fmod(anim.currentTime, clip.durationSeconds);
                        if (anim.currentTime < 0.0f) {
                            anim.currentTime += clip.durationSeconds;
                        }
                    } else {
                        anim.currentTime = std::clamp(anim.currentTime, 0.0f, clip.durationSeconds);
                    }
                }
                clip.samplePose(anim.skeleton, anim.currentTime, anim.loop, localPose);
            } else {
                anim.skeleton.computeRestLocalTransforms(localPose);
            }
            anim.skeleton.computeSkinMatrices(localPose, anim.skinMatrices);
        });
}

void Scene::updateAudio(Sound::SoundEngine& soundEngine, float dtSeconds) {
    soundEngine.update(dtSeconds);

    // Sync listener from primary 3D camera or fallback 2D camera
    bool listenerSet = false;
    world_.each<ECS::Transform3D, ECS::Camera3DComponent>(
        [&](ECS::EntityId, const ECS::Transform3D& tr3, const ECS::Camera3DComponent& cam3) {
            if (!cam3.primary || listenerSet) return;
            const float cy = std::cos(cam3.yawRadians);
            const float sy = std::sin(cam3.yawRadians);
            const float cp = std::cos(cam3.pitchRadians);
            const float sp = std::sin(cam3.pitchRadians);
            const Vec3 forward{sy * cp, -sp, cy * cp};
            soundEngine.setListener3D(tr3.worldPosition, forward, {0.0f, 1.0f, 0.0f});
            listenerSet = true;
        });
    if (!listenerSet) {
        world_.each<ECS::Transform2D, ECS::CameraComponent>(
            [&](ECS::EntityId, const ECS::Transform2D& tr2, const ECS::CameraComponent& cam2) {
                if (!cam2.primary || listenerSet) return;
                soundEngine.setListener2D(tr2.worldPosition);
                listenerSet = true;
            });
    }

    world_.each<ECS::AudioSource3DComponent>(
        [&](ECS::EntityId e, ECS::AudioSource3DComponent& src) {
            if (src.playOnStart && !src.triggeredOnce) {
                src.playing = true;
                src.triggeredOnce = true;
            }
            if (!src.playing) {
                if (src.activeVoiceGen != 0u) {
                    soundEngine.stopVoice({src.activeVoiceSlot, src.activeVoiceGen});
                    src.activeVoiceSlot = 0u;
                    src.activeVoiceGen = 0u;
                }
                return;
            }
            if (src.activeVoiceGen == 0u && !src.clipUri.empty()) {
                Audio::PlayParams params;
                params.volume = src.volume;
                params.pitch = src.pitch;
                params.loop = src.loop;
                params.maxDistance = src.maxDistance;
                if (src.spatial) {
                    if (const auto* tr3 = world_.tryGet<ECS::Transform3D>(e)) {
                        params.spatial3D = true;
                        params.position3D = tr3->worldPosition;
                    } else if (const auto* tr2 = world_.tryGet<ECS::Transform2D>(e)) {
                        params.spatial = true;
                        params.position = tr2->worldPosition;
                    }
                }
                const Audio::VoiceHandle vh = soundEngine.playByUri(src.clipUri, params, src.seed);
                if (src.loop) {
                    src.activeVoiceSlot = vh.slot;
                    src.activeVoiceGen = vh.generation;
                } else {
                    src.activeVoiceSlot = 0u;
                    src.activeVoiceGen = 0u;
                    src.playing = false;
                }
            } else if (src.activeVoiceGen != 0u && src.spatial) {
                if (const auto* tr3 = world_.tryGet<ECS::Transform3D>(e)) {
                    soundEngine.updateVoiceSpatial3D(
                        {src.activeVoiceSlot, src.activeVoiceGen},
                        tr3->worldPosition,
                        src.pitch,
                        src.volume);
                } else {
                    soundEngine.mixer().updateVoice(
                        {src.activeVoiceSlot, src.activeVoiceGen},
                        src.pitch,
                        src.volume);
                }
            } else if (src.activeVoiceGen != 0u) {
                soundEngine.mixer().updateVoice(
                    {src.activeVoiceSlot, src.activeVoiceGen},
                    src.pitch,
                    src.volume);
            }
        });
}

bool Scene::has3DContent() const noexcept {
    auto& mutWorld = const_cast<ECS::World&>(world_);
    bool found = false;
    mutWorld.each<ECS::MeshRenderer3DComponent>([&](ECS::EntityId, const ECS::MeshRenderer3DComponent&) {
        found = true;
    });
    if (!found) {
        mutWorld.each<ECS::Camera3DComponent>([&](ECS::EntityId, const ECS::Camera3DComponent&) {
            found = true;
        });
    }
    return found;
}

void Scene::render3D(Renderer3D& renderer) {
    updateTransforms();
    if (cachedRenderer3D_ != &renderer) {
        clearCache3D();
        cachedRenderer3D_ = &renderer;
        cachedRenderer3DAlive_ = renderer.aliveToken();
    }

    renderer.clearPointLights();
    bool setDir = false;
    world_.each<ECS::Transform3D, ECS::Light3DComponent>(
        [&](ECS::EntityId, const ECS::Transform3D& tr, const ECS::Light3DComponent& lc) {
            if (lc.type == ECS::LightType3D::Directional && !setDir) {
                DirectionalLight3D sun;
                sun.direction = tr.worldRotation.rotate({0.0f, 0.0f, 1.0f}).normalized({-0.4f, -0.8f, 0.4f});
                sun.color = lc.color;
                sun.intensity = lc.intensity;
                sun.castShadows = lc.castShadows;
                renderer.setSunLight(sun);
                setDir = true;
            } else if (lc.type == ECS::LightType3D::Point) {
                PointLight3D pl;
                pl.position = tr.worldPosition;
                pl.color = lc.color;
                pl.intensity = lc.intensity;
                pl.range = lc.range;
                renderer.addPointLight(pl);
            }
        });

    world_.each<ECS::Transform3D, ECS::MeshRenderer3DComponent>(
        [&](ECS::EntityId entityId, const ECS::Transform3D& tr, const ECS::MeshRenderer3DComponent& mr) {
            if (!mr.visible) return;

            Texture2D overrideTex = renderer.whiteTexture();
            const bool hasOverrideTex = !mr.albedoTexturePath.empty();
            if (hasOverrideTex) {
                auto it = textureCache3D_.find(mr.albedoTexturePath);
                if (it != textureCache3D_.end() && it->second.isValid()) {
                    overrideTex = it->second;
                } else if (failedTextures3D_.find(mr.albedoTexturePath) == failedTextures3D_.end()) {
                    auto loadRes = renderer.loadTextureFromFile(mr.albedoTexturePath);
                    if (loadRes && loadRes.value().isValid()) {
                        overrideTex = textureCache3D_.emplace(mr.albedoTexturePath, loadRes.value()).first->second;
                    } else {
                        failedTextures3D_.insert(mr.albedoTexturePath);
                    }
                }
            }

            ECS::Animator3DComponent* anim = world_.tryGet<ECS::Animator3DComponent>(entityId);

            if (mr.primitive == ECS::MeshPrimitive3D::SkinnedGlb && !mr.meshPath.empty()) {
                const CachedGlbAsset3D* cachedGlb = nullptr;
                auto git = glbCache3D_.find(mr.meshPath);
                if (git != glbCache3D_.end()) {
                    cachedGlb = &git->second;
                } else if (failedMeshes3D_.find(mr.meshPath) == failedMeshes3D_.end()) {
                    auto rigRes = MeshBuilder::loadGlbRiggedFile(mr.meshPath);
                    if (rigRes) {
                        CachedGlbAsset3D asset;
                        asset.skeleton = std::move(rigRes.value().skeleton);
                        asset.animations = std::move(rigRes.value().animations);
                        const std::filesystem::path glbDir = std::filesystem::path(mr.meshPath).parent_path();
                        for (const auto& sub : rigRes.value().submeshes) {
                            auto up = renderer.createMesh(sub.geometry);
                            if (!up) continue;
                            CachedGlbSubMesh3D csub;
                            csub.mesh = up.value();
                            csub.isSkinned = sub.isSkinned;
                            csub.material.albedoColor = sub.baseColorFactor;
                            csub.material.metallic = sub.metallicFactor;
                            csub.material.roughness = sub.roughnessFactor;
                            csub.material.doubleSided = sub.doubleSided;
                            csub.material.albedoTexture = renderer.whiteTexture();
                            if (!sub.embeddedTextureBytes.empty()) {
                                auto imgRes = ImageLoader::loadFromMemory(
                                    sub.embeddedTextureBytes.data(), sub.embeddedTextureBytes.size());
                                if (imgRes) {
                                    auto texRes = renderer.createTextureFromRgba(
                                        imgRes.value().width, imgRes.value().height,
                                        imgRes.value().rgbaPixels.data());
                                    if (texRes && texRes.value().isValid()) {
                                        csub.material.albedoTexture = texRes.value();
                                        asset.ownedTextures.push_back(texRes.value());
                                    }
                                }
                            } else if (!sub.textureUri.empty()) {
                                const std::filesystem::path uriPath(sub.textureUri);
                                const std::string resolvedPath = uriPath.is_relative() && !glbDir.empty()
                                    ? (glbDir / uriPath).lexically_normal().string()
                                    : sub.textureUri;
                                auto texRes = renderer.loadTextureFromFile(resolvedPath);
                                if (!texRes && resolvedPath != sub.textureUri) {
                                    texRes = renderer.loadTextureFromFile(sub.textureUri);
                                }
                                if (texRes && texRes.value().isValid()) {
                                    csub.material.albedoTexture = texRes.value();
                                    asset.ownedTextures.push_back(texRes.value());
                                }
                            }
                            asset.submeshes.push_back(csub);
                        }
                        if (!asset.submeshes.empty()) {
                            cachedGlb = &glbCache3D_.emplace(mr.meshPath, std::move(asset)).first->second;
                        } else {
                            failedMeshes3D_.insert(mr.meshPath);
                        }
                    } else {
                        failedMeshes3D_.insert(mr.meshPath);
                    }
                }

                if (cachedGlb != nullptr) {
                    if (anim != nullptr && anim->skeleton.isEmpty() && !cachedGlb->skeleton.isEmpty()) {
                        anim->skeleton = cachedGlb->skeleton;
                        anim->clips = cachedGlb->animations;
                        std::vector<Mat4> localPose;
                        if (anim->playing && !anim->clips.empty()) {
                            const std::uint32_t ci = std::min<std::uint32_t>(
                                anim->activeClipIndex,
                                static_cast<std::uint32_t>(anim->clips.size() - 1u));
                            anim->clips[ci].samplePose(anim->skeleton, anim->currentTime, anim->loop, localPose);
                        } else {
                            anim->skeleton.computeRestLocalTransforms(localPose);
                        }
                        anim->skeleton.computeSkinMatrices(localPose, anim->skinMatrices);
                    }

                    for (const auto& sub : cachedGlb->submeshes) {
                        MeshDrawDesc draw;
                        draw.mesh = sub.mesh;
                        draw.model = tr.worldMatrix;
                        draw.castShadows = mr.castShadows;
                        draw.material = sub.material;
                        draw.material.albedoColor = {
                            sub.material.albedoColor.r * mr.albedoColor.r,
                            sub.material.albedoColor.g * mr.albedoColor.g,
                            sub.material.albedoColor.b * mr.albedoColor.b,
                            sub.material.albedoColor.a * mr.albedoColor.a,
                        };
                        draw.material.emissiveColor = mr.emissiveColor;
                        draw.material.emissiveIntensity = mr.emissiveIntensity;
                        draw.material.albedoTexture = hasOverrideTex ? overrideTex : sub.material.albedoTexture;
                        draw.material.receiveShadows = mr.receiveShadows;
                        draw.material.doubleSided = sub.material.doubleSided || mr.doubleSided;
                        if (sub.isSkinned && anim != nullptr && !anim->skinMatrices.empty()) {
                            draw.skinMatrices = anim->skinMatrices;
                        }
                        renderer.submitMesh(draw);
                    }
                    return;
                }
            }

            Mesh3D mesh{};
            switch (mr.primitive) {
            case ECS::MeshPrimitive3D::Cube: mesh = renderer.cubeMesh(); break;
            case ECS::MeshPrimitive3D::Sphere: mesh = renderer.sphereMesh(); break;
            case ECS::MeshPrimitive3D::Plane: mesh = renderer.planeMesh(); break;
            case ECS::MeshPrimitive3D::Capsule: mesh = renderer.capsuleMesh(); break;
            case ECS::MeshPrimitive3D::Cylinder: mesh = renderer.cylinderMesh(); break;
            case ECS::MeshPrimitive3D::CustomObj:
            case ECS::MeshPrimitive3D::SkinnedGlb:
                if (!mr.meshPath.empty()) {
                    auto it = meshCache3D_.find(mr.meshPath);
                    if (it != meshCache3D_.end() && it->second.isValid()) {
                        mesh = it->second;
                    } else if (failedMeshes3D_.find(mr.meshPath) == failedMeshes3D_.end()) {
                        auto objRes = MeshBuilder::loadObjFile(mr.meshPath);
                        if (objRes) {
                            auto up = renderer.createMesh(objRes.value());
                            if (up) {
                                mesh = meshCache3D_.emplace(mr.meshPath, up.value()).first->second;
                            } else {
                                failedMeshes3D_.insert(mr.meshPath);
                            }
                        } else {
                            failedMeshes3D_.insert(mr.meshPath);
                        }
                    }
                }
                if (!mesh.isValid()) mesh = renderer.cubeMesh();
                break;
            }

            MeshDrawDesc draw;
            draw.mesh = mesh;
            draw.model = tr.worldMatrix;
            draw.castShadows = mr.castShadows;
            draw.material.albedoColor = mr.albedoColor;
            draw.material.metallic = mr.metallic;
            draw.material.roughness = mr.roughness;
            draw.material.emissiveColor = mr.emissiveColor;
            draw.material.emissiveIntensity = mr.emissiveIntensity;
            draw.material.albedoTexture = overrideTex;
            draw.material.receiveShadows = mr.receiveShadows;
            draw.material.doubleSided = mr.doubleSided;
            if (anim != nullptr && !anim->skinMatrices.empty()) {
                draw.skinMatrices = anim->skinMatrices;
            }
            renderer.submitMesh(draw);
        });
}

void Scene::render(Renderer2D& renderer) {
    updateTransforms();
    if (cachedRenderer_ != &renderer) {
        clearTextureCache();
        cachedRenderer_ = &renderer;
        cachedRendererAlive_ = renderer.aliveToken();
    }
    world_.each<ECS::Transform2D, ECS::SpriteComponent>(
        [&](ECS::EntityId, const ECS::Transform2D& tr, const ECS::SpriteComponent& sp) {
            if (!sp.visible) {
                return;
            }
            Texture2D tex = renderer.whiteTexture();
            if (!sp.texturePath.empty()) {
                auto it = textureCache_.find(sp.texturePath);
                if (it != textureCache_.end() && it->second.isValid()) {
                    tex = it->second;
                } else if (failedTextures_.find(sp.texturePath) == failedTextures_.end()) {
                    auto loadRes = renderer.loadTextureFromFile(sp.texturePath);
                    if (loadRes && loadRes.value().isValid()) {
                        it = textureCache_.emplace(sp.texturePath, loadRes.value()).first;
                        tex = it->second;
                    } else {
                        failedTextures_.insert(sp.texturePath);
                    }
                }
            }
            SpriteDesc desc;
            desc.texture = tex;
            desc.position = tr.worldPosition;
            desc.size = {sp.size.x * tr.worldScale.x, sp.size.y * tr.worldScale.y};
            desc.origin = sp.origin;
            desc.color = sp.color;
            desc.uv = sp.uv;
            desc.rotationRadians = tr.worldRotationRadians;
            desc.layer = sp.layer;
            desc.depth = sp.depth;
            renderer.drawSprite(desc);
        });
}

std::vector<ECS::EntityId> Scene::instantiatePrefab(const Prefab& prefab, Vec2 offset) {
    std::vector<ECS::EntityId> spawned;
    spawned.reserve(prefab.entities.size());

    for (std::size_t i = 0; i < prefab.entities.size(); ++i) {
        const auto& tmpl = prefab.entities[i];
        ECS::EntityId parent = ECS::EntityId::null();
        if (tmpl.parentTemplateIndex >= 0 &&
            static_cast<std::size_t>(tmpl.parentTemplateIndex) < spawned.size()) {
            parent = spawned[static_cast<std::size_t>(tmpl.parentTemplateIndex)];
        }
        ECS::EntityId e = createEntity(tmpl.name, parent);
        auto tr = tmpl.transform;
        if (parent.isNull()) {
            tr.position = tr.position + offset;
        }
        world_.add<ECS::Transform2D>(e, tr);
        if (tmpl.hasSprite) {
            world_.add<ECS::SpriteComponent>(e, tmpl.sprite);
        }
        if (tmpl.hasRigidBody) {
            world_.add<Physics2D::RigidBody2DComponent>(e, tmpl.rigidBody);
        }
        if (tmpl.tags != 0) {
            world_.add<ECS::TagComponent>(e, ECS::TagComponent{tmpl.tags});
        }
        spawned.push_back(e);
    }
    return spawned;
}

void Scene::mergeAdditive(const Scene& other) {
    const auto entities = other.world_.allAliveEntities();
    std::unordered_map<std::uint64_t, ECS::EntityId> mapIds;
    auto keyOf = [](ECS::EntityId e) -> std::uint64_t {
        return (static_cast<std::uint64_t>(e.index) << 32u) | e.generation;
    };

    for (ECS::EntityId src : entities) {
        const auto* nc = other.world_.tryGet<ECS::NameComponent>(src);
        ECS::EntityId dst = createEntity(nc ? nc->name : "Entity");
        mapIds[keyOf(src)] = dst;
        if (const auto* tr = other.world_.tryGet<ECS::Transform2D>(src)) {
            world_.add<ECS::Transform2D>(dst, *tr);
        }
        if (const auto* sp = other.world_.tryGet<ECS::SpriteComponent>(src)) {
            world_.add<ECS::SpriteComponent>(dst, *sp);
        }
        if (const auto* rb = other.world_.tryGet<Physics2D::RigidBody2DComponent>(src)) {
            auto copyRb = *rb;
            copyRb.runtimeHandle = {};
            world_.add<Physics2D::RigidBody2DComponent>(dst, copyRb);
        }
        if (const auto* tg = other.world_.tryGet<ECS::TagComponent>(src)) {
            world_.add<ECS::TagComponent>(dst, *tg);
        }
        if (const auto* cam = other.world_.tryGet<ECS::CameraComponent>(src)) {
            world_.add<ECS::CameraComponent>(dst, *cam);
        }
        if (const auto* tr3 = other.world_.tryGet<ECS::Transform3D>(src)) {
            world_.add<ECS::Transform3D>(dst, *tr3);
        }
        if (const auto* mr3 = other.world_.tryGet<ECS::MeshRenderer3DComponent>(src)) {
            world_.add<ECS::MeshRenderer3DComponent>(dst, *mr3);
        }
        if (const auto* cam3 = other.world_.tryGet<ECS::Camera3DComponent>(src)) {
            world_.add<ECS::Camera3DComponent>(dst, *cam3);
        }
        if (const auto* l3 = other.world_.tryGet<ECS::Light3DComponent>(src)) {
            world_.add<ECS::Light3DComponent>(dst, *l3);
        }
        if (const auto* rb3 = other.world_.tryGet<Physics3D::RigidBody3DComponent>(src)) {
            auto copyRb3 = *rb3;
            copyRb3.runtimeHandle = {};
            world_.add<Physics3D::RigidBody3DComponent>(dst, copyRb3);
        }
    }

    for (ECS::EntityId src : entities) {
        const auto* h = other.world_.tryGet<ECS::Hierarchy>(src);
        if (h != nullptr && !h->parent.isNull()) {
            auto itC = mapIds.find(keyOf(src));
            auto itP = mapIds.find(keyOf(h->parent));
            if (itC != mapIds.end() && itP != mapIds.end()) {
                (void)setParent(itC->second, itP->second);
            }
        }
    }
}

void Scene::applyTransformEdit(ECS::EntityId entity, const ECS::Transform2D& newTransform) {
    auto* tr = world_.tryGet<ECS::Transform2D>(entity);
    if (tr == nullptr) {
        return;
    }
    undoStack_.push_back(TransformUndoEntry{entity, *tr, newTransform});
    redoStack_.clear();
    *tr = newTransform;
}

bool Scene::undo() {
    if (undoStack_.empty()) {
        return false;
    }
    const auto entry = undoStack_.back();
    undoStack_.pop_back();
    if (auto* tr = world_.tryGet<ECS::Transform2D>(entry.entity)) {
        *tr = entry.before;
        redoStack_.push_back(entry);
        return true;
    }
    return false;
}

bool Scene::redo() {
    if (redoStack_.empty()) {
        return false;
    }
    const auto entry = redoStack_.back();
    redoStack_.pop_back();
    if (auto* tr = world_.tryGet<ECS::Transform2D>(entry.entity)) {
        *tr = entry.after;
        undoStack_.push_back(entry);
        return true;
    }
    return false;
}

std::string Scene::serializeToText() const {
    const auto entities = world_.allAliveEntities();
    std::unordered_map<std::uint64_t, std::int32_t> idxMap;
    auto keyOf = [](ECS::EntityId e) -> std::uint64_t {
        return (static_cast<std::uint64_t>(e.index) << 32u) | e.generation;
    };
    for (std::size_t i = 0; i < entities.size(); ++i) {
        idxMap[keyOf(entities[i])] = static_cast<std::int32_t>(i);
    }

    std::ostringstream os;
    os << "matrix_scene_version=" << kCurrentSchemaVersion << "\n";
    os << "scene_name=\"" << escapeQuoted(name_) << "\"\n";
    os << "entity_count=" << entities.size() << "\n";

    for (std::size_t i = 0; i < entities.size(); ++i) {
        const ECS::EntityId e = entities[i];
        const auto* nc = world_.tryGet<ECS::NameComponent>(e);
        const auto* tr = world_.tryGet<ECS::Transform2D>(e);
        const auto* h = world_.tryGet<ECS::Hierarchy>(e);
        const auto* sp = world_.tryGet<ECS::SpriteComponent>(e);
        const auto* cam = world_.tryGet<ECS::CameraComponent>(e);
        const auto* tag = world_.tryGet<ECS::TagComponent>(e);
        const auto* rb = world_.tryGet<Physics2D::RigidBody2DComponent>(e);
        const auto* tr3 = world_.tryGet<ECS::Transform3D>(e);
        const auto* mr3 = world_.tryGet<ECS::MeshRenderer3DComponent>(e);
        const auto* cam3 = world_.tryGet<ECS::Camera3DComponent>(e);
        const auto* l3 = world_.tryGet<ECS::Light3DComponent>(e);
        const auto* rb3 = world_.tryGet<Physics3D::RigidBody3DComponent>(e);
        const auto* aud3 = world_.tryGet<ECS::AudioSource3DComponent>(e);

        std::int32_t parentIdx = -1;
        if (h != nullptr && !h->parent.isNull()) {
            if (auto it = idxMap.find(keyOf(h->parent)); it != idxMap.end()) {
                parentIdx = it->second;
            }
        }

        os << "entity " << i
           << " name=\"" << escapeQuoted(nc ? nc->name : std::string("Entity")) << "\""
           << " parent=" << parentIdx;
        if (tr != nullptr) {
            os << " pos=" << tr->position.x << "," << tr->position.y
               << " rot=" << tr->rotationRadians
               << " scale=" << tr->scale.x << "," << tr->scale.y;
        }
        if (sp != nullptr) {
            os << " sprite=" << sp->size.x << "," << sp->size.y
               << "," << sp->color.r << "," << sp->color.g << "," << sp->color.b << "," << sp->color.a
               << "," << sp->layer << "," << (sp->visible ? 1 : 0);
            if (!sp->texturePath.empty()) {
                os << " tex=\"" << escapeQuoted(sp->texturePath) << "\"";
            }
            if (sp->uv.x != 0.0f || sp->uv.y != 0.0f || sp->uv.width != 1.0f || sp->uv.height != 1.0f) {
                os << " uv=" << sp->uv.x << "," << sp->uv.y << "," << sp->uv.width << "," << sp->uv.height;
            }
        }
        if (cam != nullptr) {
            os << " camera=" << cam->zoom << "," << (cam->primary ? 1 : 0) << "," << (cam->pixelPerfect ? 1 : 0);
        }
        if (tag != nullptr) {
            os << " tags=" << tag->tags;
        }
        if (rb != nullptr) {
            os << " rb=" << static_cast<int>(rb->type)
               << "," << static_cast<int>(rb->shape)
               << "," << rb->mass
               << "," << rb->friction
               << "," << rb->restitution
               << "," << rb->gravityScale
               << "," << rb->halfExtents.x
               << "," << rb->halfExtents.y
               << "," << rb->circleRadius
               << "," << (rb->fixedRotation ? 1 : 0)
               << "," << (rb->isTrigger ? 1 : 0);
        }
        if (tr3 != nullptr) {
            os << " tr3=" << tr3->position.x << "," << tr3->position.y << "," << tr3->position.z
               << "," << tr3->rotation.x << "," << tr3->rotation.y << "," << tr3->rotation.z << "," << tr3->rotation.w
               << "," << tr3->scale.x << "," << tr3->scale.y << "," << tr3->scale.z;
        }
        if (mr3 != nullptr) {
            os << " mesh3d=" << static_cast<int>(mr3->primitive)
               << "," << mr3->albedoColor.r << "," << mr3->albedoColor.g << "," << mr3->albedoColor.b << "," << mr3->albedoColor.a
               << "," << mr3->metallic << "," << mr3->roughness
               << "," << mr3->emissiveColor.r << "," << mr3->emissiveColor.g << "," << mr3->emissiveColor.b << "," << mr3->emissiveIntensity
               << "," << (mr3->castShadows ? 1 : 0) << "," << (mr3->receiveShadows ? 1 : 0)
               << "," << (mr3->doubleSided ? 1 : 0) << "," << (mr3->visible ? 1 : 0);
            if (!mr3->meshPath.empty()) {
                os << " mpath=\"" << escapeQuoted(mr3->meshPath) << "\"";
            }
            if (!mr3->albedoTexturePath.empty()) {
                os << " mtex=\"" << escapeQuoted(mr3->albedoTexturePath) << "\"";
            }
        }
        if (cam3 != nullptr) {
            os << " cam3d=" << cam3->fovDegrees << "," << cam3->nearPlane << "," << cam3->farPlane
               << "," << cam3->yawRadians << "," << cam3->pitchRadians << "," << (cam3->primary ? 1 : 0);
        }
        if (l3 != nullptr) {
            os << " light3d=" << static_cast<int>(l3->type)
               << "," << l3->color.r << "," << l3->color.g << "," << l3->color.b << "," << l3->color.a
               << "," << l3->intensity << "," << l3->range << "," << (l3->castShadows ? 1 : 0);
        }
        if (rb3 != nullptr) {
            os << " rb3d=" << static_cast<int>(rb3->type)
               << "," << static_cast<int>(rb3->shape)
               << "," << rb3->mass << "," << rb3->friction << "," << rb3->restitution << "," << rb3->gravityScale
               << "," << rb3->halfExtents.x << "," << rb3->halfExtents.y << "," << rb3->halfExtents.z
               << "," << rb3->radius << "," << rb3->halfHeight
               << "," << (rb3->fixedRotation ? 1 : 0) << "," << (rb3->isTrigger ? 1 : 0);
        }
        if (aud3 != nullptr) {
            os << " audio3d=" << aud3->volume << "," << aud3->pitch << "," << aud3->maxDistance
               << "," << aud3->seed << "," << aud3->variation
               << "," << (aud3->loop ? 1 : 0) << "," << (aud3->spatial ? 1 : 0)
               << "," << (aud3->playing ? 1 : 0) << "," << (aud3->playOnStart ? 1 : 0);
            if (!aud3->clipUri.empty()) {
                os << " auri=\"" << escapeQuoted(aud3->clipUri) << "\"";
            }
        }
        os << "\n";
    }
    return os.str();
}

Result<void> Scene::deserializeFromText(std::string_view text) {
    if (text.size() > kMaxSceneBytes) {
        return Result<void>::err(ErrorCode::InvalidArgument, "Scene file exceeds maximum size");
    }

    std::istringstream is{std::string(text)};
    std::string line;
    std::uint32_t version = 0;
    std::string loadedName = "Scene";

    struct PendingEntity {
        std::string name;
        std::int32_t parent = -1;
        ECS::Transform2D tr{};
        bool hasSprite = false;
        ECS::SpriteComponent sp{};
        bool hasCamera = false;
        ECS::CameraComponent cam{};
        bool hasTags = false;
        ECS::TagComponent tag{};
        bool hasRigidBody = false;
        Physics2D::RigidBody2DComponent rb{};
        bool hasTransform3D = false;
        ECS::Transform3D tr3{};
        bool hasMesh3D = false;
        ECS::MeshRenderer3DComponent mr3{};
        bool hasCam3D = false;
        ECS::Camera3DComponent cam3{};
        bool hasLight3D = false;
        ECS::Light3DComponent l3{};
        bool hasRigidBody3D = false;
        Physics3D::RigidBody3DComponent rb3{};
        bool hasAudio3D = false;
        ECS::AudioSource3DComponent aud3{};
    };
    std::vector<PendingEntity> parsed;

    while (std::getline(is, line)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }
        if (line.rfind("matrix_scene_version=", 0) == 0) {
            version = static_cast<std::uint32_t>(std::strtoul(line.c_str() + 21, nullptr, 10));
            if (version == 0 || version > kCurrentSchemaVersion) {
                return Result<void>::err(ErrorCode::NotSupported,
                                         "Unsupported .matrixscene schema version");
            }
        } else if (line.rfind("scene_name=", 0) == 0) {
            const std::string rawName = line.substr(11);
            if (rawName.size() >= 2 && rawName.front() == '"') {
                std::size_t unused = 0;
                if (!parseQuotedAfter(rawName, 0, loadedName, unused)) {
                    loadedName = rawName;
                }
            } else {
                loadedName.clear();
                for (std::size_t k = 0; k < rawName.size(); ++k) {
                    if (rawName[k] == '\\' && k + 1 < rawName.size()) {
                        loadedName.push_back(rawName[k + 1] == 'n' ? '\n' : rawName[k + 1]);
                        ++k;
                    } else if (rawName[k] != '\r') {
                        loadedName.push_back(rawName[k]);
                    }
                }
            }
        } else if (line.rfind("entity ", 0) == 0) {
            PendingEntity pe;
            std::size_t scanStart = 0;
            const auto q1 = line.find("name=\"");
            if (q1 != std::string::npos) {
                if (!parseQuotedAfter(line, q1 + 5, pe.name, scanStart)) {
                    return Result<void>::err(ErrorCode::IoFailure, "Malformed entity name quote");
                }
            }
            const std::string_view rest = std::string_view(line).substr(scanStart);
            if (const auto texPos = findAttributeKey(rest, "tex=\""); texPos != std::string_view::npos) {
                std::size_t unused = 0;
                (void)parseQuotedAfter(rest, texPos + 4, pe.sp.texturePath, unused);
            }
            if (const auto uvPos = findAttributeKey(rest, "uv="); uvPos != std::string_view::npos) {
                const char* p = rest.data() + uvPos + 3;
                char* endPtr = nullptr;
                auto nextF = [&]() -> float {
                    const float v = std::strtof(p, &endPtr);
                    p = (endPtr && *endPtr == ',') ? (endPtr + 1) : endPtr;
                    return v;
                };
                const float ux = nextF();
                const float uy = nextF();
                const float uw = nextF();
                const float uh = nextF();
                if (uw > 0.0f && uh > 0.0f) {
                    pe.sp.uv = {ux, uy, uw, uh};
                }
            }
            if (const auto pPos = rest.find("parent="); pPos != std::string_view::npos) {
                pe.parent = std::atoi(rest.data() + pPos + 7);
            }
            if (const auto posIdx = rest.find("pos="); posIdx != std::string_view::npos) {
                char* endPtr = nullptr;
                pe.tr.position.x = std::strtof(rest.data() + posIdx + 4, &endPtr);
                if (endPtr && *endPtr == ',') {
                    pe.tr.position.y = std::strtof(endPtr + 1, nullptr);
                }
            }
            if (const auto rotIdx = rest.find("rot="); rotIdx != std::string_view::npos) {
                pe.tr.rotationRadians = std::strtof(rest.data() + rotIdx + 4, nullptr);
            }
            if (const auto scIdx = rest.find("scale="); scIdx != std::string_view::npos) {
                char* endPtr = nullptr;
                pe.tr.scale.x = std::strtof(rest.data() + scIdx + 6, &endPtr);
                if (endPtr && *endPtr == ',') {
                    pe.tr.scale.y = std::strtof(endPtr + 1, nullptr);
                }
            }
            if (const auto spIdx = rest.find("sprite="); spIdx != std::string_view::npos) {
                const char* p = rest.data() + spIdx + 7;
                char* endPtr = nullptr;
                auto nextFloat = [&]() -> float {
                    const float v = std::strtof(p, &endPtr);
                    p = (endPtr && *endPtr == ',') ? (endPtr + 1) : endPtr;
                    return v;
                };
                pe.sp.size.x = nextFloat();
                pe.sp.size.y = nextFloat();
                pe.sp.color.r = nextFloat();
                pe.sp.color.g = nextFloat();
                pe.sp.color.b = nextFloat();
                pe.sp.color.a = nextFloat();
                const long layer = std::strtol(p, &endPtr, 10);
                p = (endPtr && *endPtr == ',') ? (endPtr + 1) : endPtr;
                const long vis = std::strtol(p, nullptr, 10);
                pe.sp.layer = static_cast<std::int16_t>(layer);
                pe.sp.visible = (vis != 0);
                pe.hasSprite = true;
            }
            if (const auto camIdx = rest.find("camera="); camIdx != std::string_view::npos) {
                const char* p = rest.data() + camIdx + 7;
                char* endPtr = nullptr;
                pe.cam.zoom = std::strtof(p, &endPtr);
                p = (endPtr && *endPtr == ',') ? (endPtr + 1) : endPtr;
                pe.cam.primary = (std::strtol(p, &endPtr, 10) != 0);
                p = (endPtr && *endPtr == ',') ? (endPtr + 1) : endPtr;
                pe.cam.pixelPerfect = (std::strtol(p, nullptr, 10) != 0);
                pe.hasCamera = true;
            }
            if (const auto tagIdx = rest.find("tags="); tagIdx != std::string_view::npos) {
                pe.tag.tags = std::strtoull(rest.data() + tagIdx + 5, nullptr, 10);
                pe.hasTags = true;
            }
            if (const auto rbIdx = rest.find("rb="); rbIdx != std::string_view::npos) {
                const char* p = rest.data() + rbIdx + 3;
                char* endPtr = nullptr;
                auto nextInt = [&]() -> long {
                    const long v = std::strtol(p, &endPtr, 10);
                    p = (endPtr && *endPtr == ',') ? (endPtr + 1) : endPtr;
                    return v;
                };
                auto nextFloat = [&]() -> float {
                    const float v = std::strtof(p, &endPtr);
                    p = (endPtr && *endPtr == ',') ? (endPtr + 1) : endPtr;
                    return v;
                };
                pe.rb.type = static_cast<Physics2D::BodyType>(std::clamp<long>(nextInt(), 0, 2));
                pe.rb.shape = static_cast<Physics2D::ShapeType>(std::clamp<long>(nextInt(), 0, 3));
                pe.rb.mass = nextFloat();
                pe.rb.friction = nextFloat();
                pe.rb.restitution = nextFloat();
                pe.rb.gravityScale = nextFloat();
                pe.rb.halfExtents.x = nextFloat();
                pe.rb.halfExtents.y = nextFloat();
                pe.rb.circleRadius = nextFloat();
                pe.rb.fixedRotation = (nextInt() != 0);
                pe.rb.isTrigger = (std::strtol(p, nullptr, 10) != 0);
                pe.hasRigidBody = true;
            }
            if (const auto mpathPos = rest.find("mpath=\""); mpathPos != std::string_view::npos) {
                std::size_t unused = 0;
                (void)parseQuotedAfter(rest, mpathPos + 6, pe.mr3.meshPath, unused);
            }
            if (const auto mtexPos = rest.find("mtex=\""); mtexPos != std::string_view::npos) {
                std::size_t unused = 0;
                (void)parseQuotedAfter(rest, mtexPos + 5, pe.mr3.albedoTexturePath, unused);
            }
            if (const auto t3Pos = rest.find("tr3="); t3Pos != std::string_view::npos) {
                const char* p = rest.data() + t3Pos + 4;
                char* endPtr = nullptr;
                auto nf = [&]() -> float {
                    const float v = std::strtof(p, &endPtr);
                    p = (endPtr && *endPtr == ',') ? (endPtr + 1) : endPtr;
                    return v;
                };
                pe.tr3.position.x = nf(); pe.tr3.position.y = nf(); pe.tr3.position.z = nf();
                pe.tr3.rotation.x = nf(); pe.tr3.rotation.y = nf(); pe.tr3.rotation.z = nf(); pe.tr3.rotation.w = nf();
                pe.tr3.scale.x = nf(); pe.tr3.scale.y = nf(); pe.tr3.scale.z = std::strtof(p, nullptr);
                pe.hasTransform3D = true;
            }
            if (const auto m3Pos = rest.find("mesh3d="); m3Pos != std::string_view::npos) {
                const char* p = rest.data() + m3Pos + 7;
                char* endPtr = nullptr;
                auto ni = [&]() -> long {
                    const long v = std::strtol(p, &endPtr, 10);
                    p = (endPtr && *endPtr == ',') ? (endPtr + 1) : endPtr;
                    return v;
                };
                auto nf = [&]() -> float {
                    const float v = std::strtof(p, &endPtr);
                    p = (endPtr && *endPtr == ',') ? (endPtr + 1) : endPtr;
                    return v;
                };
                pe.mr3.primitive = static_cast<ECS::MeshPrimitive3D>(std::clamp<long>(ni(), 0, 6));
                pe.mr3.albedoColor.r = nf(); pe.mr3.albedoColor.g = nf(); pe.mr3.albedoColor.b = nf(); pe.mr3.albedoColor.a = nf();
                pe.mr3.metallic = nf(); pe.mr3.roughness = nf();
                pe.mr3.emissiveColor.r = nf(); pe.mr3.emissiveColor.g = nf(); pe.mr3.emissiveColor.b = nf(); pe.mr3.emissiveIntensity = nf();
                pe.mr3.castShadows = (ni() != 0);
                pe.mr3.receiveShadows = (ni() != 0);
                pe.mr3.doubleSided = (ni() != 0);
                pe.mr3.visible = (std::strtol(p, nullptr, 10) != 0);
                pe.hasMesh3D = true;
            }
            if (const auto c3Pos = rest.find("cam3d="); c3Pos != std::string_view::npos) {
                const char* p = rest.data() + c3Pos + 6;
                char* endPtr = nullptr;
                auto nf = [&]() -> float {
                    const float v = std::strtof(p, &endPtr);
                    p = (endPtr && *endPtr == ',') ? (endPtr + 1) : endPtr;
                    return v;
                };
                pe.cam3.fovDegrees = nf(); pe.cam3.nearPlane = nf(); pe.cam3.farPlane = nf();
                pe.cam3.yawRadians = nf(); pe.cam3.pitchRadians = nf();
                pe.cam3.primary = (std::strtol(p, nullptr, 10) != 0);
                pe.hasCam3D = true;
            }
            if (const auto l3Pos = rest.find("light3d="); l3Pos != std::string_view::npos) {
                const char* p = rest.data() + l3Pos + 8;
                char* endPtr = nullptr;
                auto ni = [&]() -> long {
                    const long v = std::strtol(p, &endPtr, 10);
                    p = (endPtr && *endPtr == ',') ? (endPtr + 1) : endPtr;
                    return v;
                };
                auto nf = [&]() -> float {
                    const float v = std::strtof(p, &endPtr);
                    p = (endPtr && *endPtr == ',') ? (endPtr + 1) : endPtr;
                    return v;
                };
                pe.l3.type = static_cast<ECS::LightType3D>(std::clamp<long>(ni(), 0, 1));
                pe.l3.color.r = nf(); pe.l3.color.g = nf(); pe.l3.color.b = nf(); pe.l3.color.a = nf();
                pe.l3.intensity = nf(); pe.l3.range = nf();
                pe.l3.castShadows = (std::strtol(p, nullptr, 10) != 0);
                pe.hasLight3D = true;
            }
            if (const auto rb3Pos = rest.find("rb3d="); rb3Pos != std::string_view::npos) {
                const char* p = rest.data() + rb3Pos + 5;
                char* endPtr = nullptr;
                auto ni = [&]() -> long {
                    const long v = std::strtol(p, &endPtr, 10);
                    p = (endPtr && *endPtr == ',') ? (endPtr + 1) : endPtr;
                    return v;
                };
                auto nf = [&]() -> float {
                    const float v = std::strtof(p, &endPtr);
                    p = (endPtr && *endPtr == ',') ? (endPtr + 1) : endPtr;
                    return v;
                };
                pe.rb3.type = static_cast<Physics3D::BodyType3D>(std::clamp<long>(ni(), 0, 2));
                pe.rb3.shape = static_cast<Physics3D::ShapeType3D>(std::clamp<long>(ni(), 0, 2));
                pe.rb3.mass = nf(); pe.rb3.friction = nf(); pe.rb3.restitution = nf(); pe.rb3.gravityScale = nf();
                pe.rb3.halfExtents.x = nf(); pe.rb3.halfExtents.y = nf(); pe.rb3.halfExtents.z = nf();
                pe.rb3.radius = nf(); pe.rb3.halfHeight = nf();
                pe.rb3.fixedRotation = (ni() != 0);
                pe.rb3.isTrigger = (std::strtol(p, nullptr, 10) != 0);
                pe.hasRigidBody3D = true;
            }
            if (const auto a3Pos = rest.find("audio3d="); a3Pos != std::string_view::npos) {
                const char* p = rest.data() + a3Pos + 8;
                char* endPtr = nullptr;
                auto ni = [&]() -> long {
                    const long v = std::strtol(p, &endPtr, 10);
                    p = (endPtr && *endPtr == ',') ? (endPtr + 1) : endPtr;
                    return v;
                };
                auto nf = [&]() -> float {
                    const float v = std::strtof(p, &endPtr);
                    p = (endPtr && *endPtr == ',') ? (endPtr + 1) : endPtr;
                    return v;
                };
                pe.aud3.volume = nf();
                pe.aud3.pitch = nf();
                pe.aud3.maxDistance = nf();
                pe.aud3.seed = static_cast<std::uint32_t>(std::max<long>(0, ni()));
                pe.aud3.variation = nf();
                pe.aud3.loop = (ni() != 0);
                pe.aud3.spatial = (ni() != 0);
                pe.aud3.playing = (ni() != 0);
                pe.aud3.playOnStart = (std::strtol(p, nullptr, 10) != 0);
                if (const auto uPos = rest.find("auri=\""); uPos != std::string_view::npos) {
                    std::size_t unused = 0;
                    (void)parseQuotedAfter(rest, uPos + 5, pe.aud3.clipUri, unused);
                }
                pe.hasAudio3D = true;
            }
            parsed.push_back(std::move(pe));
        }
    }

    if (version == 0) {
        return Result<void>::err(ErrorCode::IoFailure, "Missing matrix_scene_version header");
    }

    const auto existing = world_.allAliveEntities();
    for (ECS::EntityId e : existing) {
        world_.destroyEntity(e);
    }
    undoStack_.clear();
    redoStack_.clear();
    name_ = std::move(loadedName);

    std::vector<ECS::EntityId> created;
    created.reserve(parsed.size());
    for (const auto& pe : parsed) {
        ECS::EntityId e = createEntity(pe.name);
        world_.add<ECS::Transform2D>(e, pe.tr);
        if (pe.hasSprite) {
            world_.add<ECS::SpriteComponent>(e, pe.sp);
        }
        if (pe.hasCamera) {
            world_.add<ECS::CameraComponent>(e, pe.cam);
        }
        if (pe.hasTags) {
            world_.add<ECS::TagComponent>(e, pe.tag);
        }
        if (pe.hasRigidBody) {
            world_.add<Physics2D::RigidBody2DComponent>(e, pe.rb);
        }
        if (pe.hasTransform3D) {
            world_.add<ECS::Transform3D>(e, pe.tr3);
        }
        if (pe.hasMesh3D) {
            world_.add<ECS::MeshRenderer3DComponent>(e, pe.mr3);
        }
        if (pe.hasCam3D) {
            world_.add<ECS::Camera3DComponent>(e, pe.cam3);
        }
        if (pe.hasLight3D) {
            world_.add<ECS::Light3DComponent>(e, pe.l3);
        }
        if (pe.hasRigidBody3D) {
            world_.add<Physics3D::RigidBody3DComponent>(e, pe.rb3);
        }
        if (pe.hasAudio3D) {
            world_.add<ECS::AudioSource3DComponent>(e, pe.aud3);
        }
        created.push_back(e);
    }
    for (std::size_t i = 0; i < parsed.size(); ++i) {
        const std::int32_t p = parsed[i].parent;
        if (p >= 0 && static_cast<std::size_t>(p) < created.size()) {
            (void)setParent(created[i], created[static_cast<std::size_t>(p)]);
        }
    }
    updateTransforms();
    return Result<void>::ok();
}

Result<void> Scene::saveTextFile(const std::string& path) const {
    const std::filesystem::path targetPath(path);
    const std::filesystem::path tempPath(path + ".tmp");
    const std::string data = serializeToText();
    {
        std::ofstream out(tempPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            return Result<void>::err(ErrorCode::IoFailure, "Failed to write scene file: " + path);
        }
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
        out.flush();
        if (!out.good()) {
            out.close();
            std::error_code rmEc;
            std::filesystem::remove(tempPath, rmEc);
            return Result<void>::err(ErrorCode::IoFailure, "Write error on scene file: " + path);
        }
    }
    std::error_code ec;
    std::filesystem::rename(tempPath, targetPath, ec);
    if (ec) {
        std::filesystem::remove(tempPath, ec);
        return Result<void>::err(ErrorCode::IoFailure, "Failed to finalize scene file: " + path);
    }
    return Result<void>::ok();
}

Result<void> Scene::loadTextFile(const std::string& path) {
    auto fileRes = AssetVFS::readFile(path, kMaxSceneBytes);
    if (!fileRes) {
        return Result<void>::err(fileRes.error());
    }
    const auto& bytes = fileRes.value();
    std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return deserializeFromText(text);
}

std::vector<std::uint8_t> Scene::serializeToBinary() const {
    const auto entities = world_.allAliveEntities();
    std::unordered_map<std::uint64_t, std::int32_t> idxMap;
    auto keyOf = [](ECS::EntityId e) -> std::uint64_t {
        return (static_cast<std::uint64_t>(e.index) << 32u) | e.generation;
    };
    for (std::size_t i = 0; i < entities.size(); ++i) {
        idxMap[keyOf(entities[i])] = static_cast<std::int32_t>(i);
    }

    std::vector<std::uint8_t> out;
    writeU32(out, kBinaryMagic);
    writeU32(out, 5u); // v5 adds SpriteComponent::uv (v4+Sound, v3+3D)
    writeString(out, name_);
    writeU32(out, static_cast<std::uint32_t>(entities.size()));

    for (ECS::EntityId e : entities) {
        const auto* nc = world_.tryGet<ECS::NameComponent>(e);
        const auto* tr = world_.tryGet<ECS::Transform2D>(e);
        const auto* h = world_.tryGet<ECS::Hierarchy>(e);
        const auto* sp = world_.tryGet<ECS::SpriteComponent>(e);
        const auto* cam = world_.tryGet<ECS::CameraComponent>(e);
        const auto* tag = world_.tryGet<ECS::TagComponent>(e);
        const auto* rb = world_.tryGet<Physics2D::RigidBody2DComponent>(e);
        const auto* tr3 = world_.tryGet<ECS::Transform3D>(e);
        const auto* mr3 = world_.tryGet<ECS::MeshRenderer3DComponent>(e);
        const auto* cam3 = world_.tryGet<ECS::Camera3DComponent>(e);
        const auto* l3 = world_.tryGet<ECS::Light3DComponent>(e);
        const auto* rb3 = world_.tryGet<Physics3D::RigidBody3DComponent>(e);
        const auto* aud3 = world_.tryGet<ECS::AudioSource3DComponent>(e);

        writeString(out, nc ? nc->name : std::string("Entity"));
        std::int32_t parentIdx = -1;
        if (h != nullptr && !h->parent.isNull()) {
            if (auto it = idxMap.find(keyOf(h->parent)); it != idxMap.end()) {
                parentIdx = it->second;
            }
        }
        writeU32(out, static_cast<std::uint32_t>(parentIdx));

        const ECS::Transform2D t = tr ? *tr : ECS::Transform2D{};
        writeF32(out, t.position.x);
        writeF32(out, t.position.y);
        writeF32(out, t.rotationRadians);
        writeF32(out, t.scale.x);
        writeF32(out, t.scale.y);

        out.push_back(sp != nullptr ? 1u : 0u);
        if (sp != nullptr) {
            writeF32(out, sp->size.x);
            writeF32(out, sp->size.y);
            writeF32(out, sp->color.r);
            writeF32(out, sp->color.g);
            writeF32(out, sp->color.b);
            writeF32(out, sp->color.a);
            writeU32(out, static_cast<std::uint32_t>(static_cast<std::int32_t>(sp->layer)));
            out.push_back(sp->visible ? 1u : 0u);
            writeString(out, sp->texturePath);
            writeF32(out, sp->uv.x);
            writeF32(out, sp->uv.y);
            writeF32(out, sp->uv.width);
            writeF32(out, sp->uv.height);
        }
        out.push_back(cam != nullptr ? 1u : 0u);
        if (cam != nullptr) {
            writeF32(out, cam->zoom);
            out.push_back(cam->primary ? 1u : 0u);
            out.push_back(cam->pixelPerfect ? 1u : 0u);
        }
        out.push_back(tag != nullptr ? 1u : 0u);
        if (tag != nullptr) {
            writeU32(out, static_cast<std::uint32_t>(tag->tags & 0xFFFFFFFFu));
            writeU32(out, static_cast<std::uint32_t>(tag->tags >> 32u));
        }
        out.push_back(rb != nullptr ? 1u : 0u);
        if (rb != nullptr) {
            out.push_back(static_cast<std::uint8_t>(rb->type));
            out.push_back(static_cast<std::uint8_t>(rb->shape));
            writeF32(out, rb->mass);
            writeF32(out, rb->friction);
            writeF32(out, rb->restitution);
            writeF32(out, rb->gravityScale);
            writeF32(out, rb->halfExtents.x);
            writeF32(out, rb->halfExtents.y);
            writeF32(out, rb->circleRadius);
            out.push_back(rb->fixedRotation ? 1u : 0u);
            out.push_back(rb->isTrigger ? 1u : 0u);
        }
        out.push_back(tr3 != nullptr ? 1u : 0u);
        if (tr3 != nullptr) {
            writeF32(out, tr3->position.x); writeF32(out, tr3->position.y); writeF32(out, tr3->position.z);
            writeF32(out, tr3->rotation.x); writeF32(out, tr3->rotation.y); writeF32(out, tr3->rotation.z); writeF32(out, tr3->rotation.w);
            writeF32(out, tr3->scale.x); writeF32(out, tr3->scale.y); writeF32(out, tr3->scale.z);
        }
        out.push_back(mr3 != nullptr ? 1u : 0u);
        if (mr3 != nullptr) {
            out.push_back(static_cast<std::uint8_t>(mr3->primitive));
            writeString(out, mr3->meshPath);
            writeF32(out, mr3->albedoColor.r); writeF32(out, mr3->albedoColor.g); writeF32(out, mr3->albedoColor.b); writeF32(out, mr3->albedoColor.a);
            writeF32(out, mr3->metallic); writeF32(out, mr3->roughness);
            writeF32(out, mr3->emissiveColor.r); writeF32(out, mr3->emissiveColor.g); writeF32(out, mr3->emissiveColor.b); writeF32(out, mr3->emissiveIntensity);
            writeString(out, mr3->albedoTexturePath);
            out.push_back(mr3->castShadows ? 1u : 0u);
            out.push_back(mr3->receiveShadows ? 1u : 0u);
            out.push_back(mr3->doubleSided ? 1u : 0u);
            out.push_back(mr3->visible ? 1u : 0u);
        }
        out.push_back(cam3 != nullptr ? 1u : 0u);
        if (cam3 != nullptr) {
            writeF32(out, cam3->fovDegrees); writeF32(out, cam3->nearPlane); writeF32(out, cam3->farPlane);
            writeF32(out, cam3->yawRadians); writeF32(out, cam3->pitchRadians);
            out.push_back(cam3->primary ? 1u : 0u);
        }
        out.push_back(l3 != nullptr ? 1u : 0u);
        if (l3 != nullptr) {
            out.push_back(static_cast<std::uint8_t>(l3->type));
            writeF32(out, l3->color.r); writeF32(out, l3->color.g); writeF32(out, l3->color.b); writeF32(out, l3->color.a);
            writeF32(out, l3->intensity); writeF32(out, l3->range);
            out.push_back(l3->castShadows ? 1u : 0u);
        }
        out.push_back(rb3 != nullptr ? 1u : 0u);
        if (rb3 != nullptr) {
            out.push_back(static_cast<std::uint8_t>(rb3->type));
            out.push_back(static_cast<std::uint8_t>(rb3->shape));
            writeF32(out, rb3->mass); writeF32(out, rb3->friction); writeF32(out, rb3->restitution); writeF32(out, rb3->gravityScale);
            writeF32(out, rb3->halfExtents.x); writeF32(out, rb3->halfExtents.y); writeF32(out, rb3->halfExtents.z);
            writeF32(out, rb3->radius); writeF32(out, rb3->halfHeight);
            out.push_back(rb3->fixedRotation ? 1u : 0u);
            out.push_back(rb3->isTrigger ? 1u : 0u);
        }
        out.push_back(aud3 != nullptr ? 1u : 0u);
        if (aud3 != nullptr) {
            writeString(out, aud3->clipUri);
            writeF32(out, aud3->volume);
            writeF32(out, aud3->pitch);
            writeF32(out, aud3->maxDistance);
            writeU32(out, aud3->seed);
            writeF32(out, aud3->variation);
            out.push_back(aud3->loop ? 1u : 0u);
            out.push_back(aud3->spatial ? 1u : 0u);
            out.push_back(aud3->playing ? 1u : 0u);
            out.push_back(aud3->playOnStart ? 1u : 0u);
        }
    }
    return out;
}

Result<void> Scene::deserializeFromBinary(const std::uint8_t* data, std::size_t sizeBytes) {
    if (data == nullptr || sizeBytes < 12 || sizeBytes > kMaxSceneBytes) {
        return Result<void>::err(ErrorCode::InvalidArgument, "Invalid binary scene buffer");
    }
    std::size_t pos = 0;
    std::uint32_t magic = 0;
    std::uint32_t version = 0;
    std::string loadedName;
    std::uint32_t count = 0;
    if (!readU32(data, sizeBytes, pos, magic) || magic != kBinaryMagic ||
        !readU32(data, sizeBytes, pos, version) || (version < 1u || version > 5u) ||
        !readString(data, sizeBytes, pos, loadedName) ||
        !readU32(data, sizeBytes, pos, count) || count > 2000000u) {
        return Result<void>::err(ErrorCode::IoFailure, "Corrupt binary scene header");
    }

    struct Pending {
        std::string name;
        std::int32_t parent = -1;
        ECS::Transform2D tr{};
        bool hasSprite = false;
        ECS::SpriteComponent sp{};
        bool hasCamera = false;
        ECS::CameraComponent cam{};
        bool hasTags = false;
        ECS::TagComponent tag{};
        bool hasRigidBody = false;
        Physics2D::RigidBody2DComponent rb{};
        bool hasTransform3D = false;
        ECS::Transform3D tr3{};
        bool hasMesh3D = false;
        ECS::MeshRenderer3DComponent mr3{};
        bool hasCam3D = false;
        ECS::Camera3DComponent cam3{};
        bool hasLight3D = false;
        ECS::Light3DComponent l3{};
        bool hasRigidBody3D = false;
        Physics3D::RigidBody3DComponent rb3{};
        bool hasAudio3D = false;
        ECS::AudioSource3DComponent aud3{};
    };
    // Minimum bytes per entity: string len(4) + parent(4) + Transform2D(20) + flags(1) = 29 bytes
    constexpr std::size_t kMinBytesPerBinaryEntity = 29u;
    if (count > (sizeBytes - pos) / kMinBytesPerBinaryEntity) {
        return Result<void>::err(ErrorCode::IoFailure, "Corrupt binary scene entity count");
    }
    std::vector<Pending> list;
    list.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        Pending& item = list.emplace_back();
        std::uint32_t pRaw = 0;
        if (!readString(data, sizeBytes, pos, item.name) ||
            !readU32(data, sizeBytes, pos, pRaw) ||
            !readF32(data, sizeBytes, pos, item.tr.position.x) ||
            !readF32(data, sizeBytes, pos, item.tr.position.y) ||
            !readF32(data, sizeBytes, pos, item.tr.rotationRadians) ||
            !readF32(data, sizeBytes, pos, item.tr.scale.x) ||
            !readF32(data, sizeBytes, pos, item.tr.scale.y) ||
            pos >= sizeBytes) {
            return Result<void>::err(ErrorCode::IoFailure, "Truncated binary scene entity");
        }
        item.parent = static_cast<std::int32_t>(pRaw);
        item.hasSprite = (data[pos++] != 0);
        if (item.hasSprite) {
            std::uint32_t layerRaw = 0;
            if (!readF32(data, sizeBytes, pos, item.sp.size.x) ||
                !readF32(data, sizeBytes, pos, item.sp.size.y) ||
                !readF32(data, sizeBytes, pos, item.sp.color.r) ||
                !readF32(data, sizeBytes, pos, item.sp.color.g) ||
                !readF32(data, sizeBytes, pos, item.sp.color.b) ||
                !readF32(data, sizeBytes, pos, item.sp.color.a) ||
                !readU32(data, sizeBytes, pos, layerRaw) ||
                pos >= sizeBytes) {
                return Result<void>::err(ErrorCode::IoFailure, "Truncated binary scene sprite");
            }
            list[i].sp.layer = static_cast<std::int16_t>(static_cast<std::int32_t>(layerRaw));
            list[i].sp.visible = (data[pos++] != 0);
            if (!readString(data, sizeBytes, pos, list[i].sp.texturePath)) {
                return Result<void>::err(ErrorCode::IoFailure, "Truncated binary sprite texturePath");
            }
            if (version >= 5u) {
                if (!readF32(data, sizeBytes, pos, list[i].sp.uv.x) ||
                    !readF32(data, sizeBytes, pos, list[i].sp.uv.y) ||
                    !readF32(data, sizeBytes, pos, list[i].sp.uv.width) ||
                    !readF32(data, sizeBytes, pos, list[i].sp.uv.height)) {
                    return Result<void>::err(ErrorCode::IoFailure, "Truncated binary sprite uv");
                }
            }
        }
        if (pos >= sizeBytes) {
            return Result<void>::err(ErrorCode::IoFailure, "Truncated binary camera flag");
        }
        list[i].hasCamera = (data[pos++] != 0);
        if (list[i].hasCamera) {
            if (!readF32(data, sizeBytes, pos, list[i].cam.zoom) || pos + 2 > sizeBytes) {
                return Result<void>::err(ErrorCode::IoFailure, "Truncated binary camera");
            }
            list[i].cam.primary = (data[pos++] != 0);
            list[i].cam.pixelPerfect = (data[pos++] != 0);
        }
        if (pos >= sizeBytes) {
            return Result<void>::err(ErrorCode::IoFailure, "Truncated binary tags flag");
        }
        list[i].hasTags = (data[pos++] != 0);
        if (list[i].hasTags) {
            std::uint32_t lo = 0, hi = 0;
            if (!readU32(data, sizeBytes, pos, lo) || !readU32(data, sizeBytes, pos, hi)) {
                return Result<void>::err(ErrorCode::IoFailure, "Truncated binary tags");
            }
            list[i].tag.tags = static_cast<std::uint64_t>(lo) | (static_cast<std::uint64_t>(hi) << 32u);
        }
        if (version >= 2u) {
            if (pos >= sizeBytes) {
                return Result<void>::err(ErrorCode::IoFailure, "Truncated binary rigidbody flag");
            }
            list[i].hasRigidBody = (data[pos++] != 0);
            if (list[i].hasRigidBody) {
                if (pos + 2u > sizeBytes) {
                    return Result<void>::err(ErrorCode::IoFailure, "Truncated binary rigidbody enum");
                }
                list[i].rb.type = static_cast<Physics2D::BodyType>(std::min<std::uint8_t>(data[pos++], 2u));
                list[i].rb.shape = static_cast<Physics2D::ShapeType>(std::min<std::uint8_t>(data[pos++], 3u));
                if (!readF32(data, sizeBytes, pos, list[i].rb.mass) ||
                    !readF32(data, sizeBytes, pos, list[i].rb.friction) ||
                    !readF32(data, sizeBytes, pos, list[i].rb.restitution) ||
                    !readF32(data, sizeBytes, pos, list[i].rb.gravityScale) ||
                    !readF32(data, sizeBytes, pos, list[i].rb.halfExtents.x) ||
                    !readF32(data, sizeBytes, pos, list[i].rb.halfExtents.y) ||
                    !readF32(data, sizeBytes, pos, list[i].rb.circleRadius) ||
                    pos + 2u > sizeBytes) {
                    return Result<void>::err(ErrorCode::IoFailure, "Truncated binary rigidbody fields");
                }
                list[i].rb.fixedRotation = (data[pos++] != 0);
                list[i].rb.isTrigger = (data[pos++] != 0);
            }
        }
        if (version >= 3u) {
            if (pos >= sizeBytes) return Result<void>::err(ErrorCode::IoFailure, "Truncated tr3 flag");
            list[i].hasTransform3D = (data[pos++] != 0);
            if (list[i].hasTransform3D) {
                if (!readF32(data, sizeBytes, pos, list[i].tr3.position.x) || !readF32(data, sizeBytes, pos, list[i].tr3.position.y) || !readF32(data, sizeBytes, pos, list[i].tr3.position.z) ||
                    !readF32(data, sizeBytes, pos, list[i].tr3.rotation.x) || !readF32(data, sizeBytes, pos, list[i].tr3.rotation.y) || !readF32(data, sizeBytes, pos, list[i].tr3.rotation.z) || !readF32(data, sizeBytes, pos, list[i].tr3.rotation.w) ||
                    !readF32(data, sizeBytes, pos, list[i].tr3.scale.x) || !readF32(data, sizeBytes, pos, list[i].tr3.scale.y) || !readF32(data, sizeBytes, pos, list[i].tr3.scale.z)) {
                    return Result<void>::err(ErrorCode::IoFailure, "Truncated binary tr3");
                }
            }
            if (pos >= sizeBytes) return Result<void>::err(ErrorCode::IoFailure, "Truncated mesh3d flag");
            list[i].hasMesh3D = (data[pos++] != 0);
            if (list[i].hasMesh3D) {
                if (pos >= sizeBytes) return Result<void>::err(ErrorCode::IoFailure, "Truncated mesh3d primitive");
                list[i].mr3.primitive = static_cast<ECS::MeshPrimitive3D>(std::min<std::uint8_t>(data[pos++], 6u));
                if (!readString(data, sizeBytes, pos, list[i].mr3.meshPath) ||
                    !readF32(data, sizeBytes, pos, list[i].mr3.albedoColor.r) || !readF32(data, sizeBytes, pos, list[i].mr3.albedoColor.g) || !readF32(data, sizeBytes, pos, list[i].mr3.albedoColor.b) || !readF32(data, sizeBytes, pos, list[i].mr3.albedoColor.a) ||
                    !readF32(data, sizeBytes, pos, list[i].mr3.metallic) || !readF32(data, sizeBytes, pos, list[i].mr3.roughness) ||
                    !readF32(data, sizeBytes, pos, list[i].mr3.emissiveColor.r) || !readF32(data, sizeBytes, pos, list[i].mr3.emissiveColor.g) || !readF32(data, sizeBytes, pos, list[i].mr3.emissiveColor.b) || !readF32(data, sizeBytes, pos, list[i].mr3.emissiveIntensity) ||
                    !readString(data, sizeBytes, pos, list[i].mr3.albedoTexturePath) || pos + 4u > sizeBytes) {
                    return Result<void>::err(ErrorCode::IoFailure, "Truncated binary mesh3d");
                }
                list[i].mr3.castShadows = (data[pos++] != 0);
                list[i].mr3.receiveShadows = (data[pos++] != 0);
                list[i].mr3.doubleSided = (data[pos++] != 0);
                list[i].mr3.visible = (data[pos++] != 0);
            }
            if (pos >= sizeBytes) return Result<void>::err(ErrorCode::IoFailure, "Truncated cam3d flag");
            list[i].hasCam3D = (data[pos++] != 0);
            if (list[i].hasCam3D) {
                if (!readF32(data, sizeBytes, pos, list[i].cam3.fovDegrees) || !readF32(data, sizeBytes, pos, list[i].cam3.nearPlane) || !readF32(data, sizeBytes, pos, list[i].cam3.farPlane) ||
                    !readF32(data, sizeBytes, pos, list[i].cam3.yawRadians) || !readF32(data, sizeBytes, pos, list[i].cam3.pitchRadians) || pos >= sizeBytes) {
                    return Result<void>::err(ErrorCode::IoFailure, "Truncated binary cam3d");
                }
                list[i].cam3.primary = (data[pos++] != 0);
            }
            if (pos >= sizeBytes) return Result<void>::err(ErrorCode::IoFailure, "Truncated light3d flag");
            list[i].hasLight3D = (data[pos++] != 0);
            if (list[i].hasLight3D) {
                if (pos >= sizeBytes) return Result<void>::err(ErrorCode::IoFailure, "Truncated light3d type");
                list[i].l3.type = static_cast<ECS::LightType3D>(std::min<std::uint8_t>(data[pos++], 1u));
                if (!readF32(data, sizeBytes, pos, list[i].l3.color.r) || !readF32(data, sizeBytes, pos, list[i].l3.color.g) || !readF32(data, sizeBytes, pos, list[i].l3.color.b) || !readF32(data, sizeBytes, pos, list[i].l3.color.a) ||
                    !readF32(data, sizeBytes, pos, list[i].l3.intensity) || !readF32(data, sizeBytes, pos, list[i].l3.range) || pos >= sizeBytes) {
                    return Result<void>::err(ErrorCode::IoFailure, "Truncated binary light3d");
                }
                list[i].l3.castShadows = (data[pos++] != 0);
            }
            if (pos >= sizeBytes) return Result<void>::err(ErrorCode::IoFailure, "Truncated rb3d flag");
            list[i].hasRigidBody3D = (data[pos++] != 0);
            if (list[i].hasRigidBody3D) {
                if (pos + 2u > sizeBytes) return Result<void>::err(ErrorCode::IoFailure, "Truncated rb3d enums");
                list[i].rb3.type = static_cast<Physics3D::BodyType3D>(std::min<std::uint8_t>(data[pos++], 2u));
                list[i].rb3.shape = static_cast<Physics3D::ShapeType3D>(std::min<std::uint8_t>(data[pos++], 2u));
                if (!readF32(data, sizeBytes, pos, list[i].rb3.mass) || !readF32(data, sizeBytes, pos, list[i].rb3.friction) || !readF32(data, sizeBytes, pos, list[i].rb3.restitution) || !readF32(data, sizeBytes, pos, list[i].rb3.gravityScale) ||
                    !readF32(data, sizeBytes, pos, list[i].rb3.halfExtents.x) || !readF32(data, sizeBytes, pos, list[i].rb3.halfExtents.y) || !readF32(data, sizeBytes, pos, list[i].rb3.halfExtents.z) ||
                    !readF32(data, sizeBytes, pos, list[i].rb3.radius) || !readF32(data, sizeBytes, pos, list[i].rb3.halfHeight) || pos + 2u > sizeBytes) {
                    return Result<void>::err(ErrorCode::IoFailure, "Truncated binary rb3d fields");
                }
                list[i].rb3.fixedRotation = (data[pos++] != 0);
                list[i].rb3.isTrigger = (data[pos++] != 0);
            }
            if (version >= 4u) {
                if (pos >= sizeBytes) return Result<void>::err(ErrorCode::IoFailure, "Truncated audio3d flag");
                list[i].hasAudio3D = (data[pos++] != 0);
                if (list[i].hasAudio3D) {
                    if (!readString(data, sizeBytes, pos, list[i].aud3.clipUri) ||
                        !readF32(data, sizeBytes, pos, list[i].aud3.volume) ||
                        !readF32(data, sizeBytes, pos, list[i].aud3.pitch) ||
                        !readF32(data, sizeBytes, pos, list[i].aud3.maxDistance) ||
                        !readU32(data, sizeBytes, pos, list[i].aud3.seed) ||
                        !readF32(data, sizeBytes, pos, list[i].aud3.variation) ||
                        pos + 4u > sizeBytes) {
                        return Result<void>::err(ErrorCode::IoFailure, "Truncated binary audio3d fields");
                    }
                    list[i].aud3.loop = (data[pos++] != 0);
                    list[i].aud3.spatial = (data[pos++] != 0);
                    list[i].aud3.playing = (data[pos++] != 0);
                    list[i].aud3.playOnStart = (data[pos++] != 0);
                }
            }
        }
    }

    for (ECS::EntityId e : world_.allAliveEntities()) {
        world_.destroyEntity(e);
    }
    name_ = std::move(loadedName);
    std::vector<ECS::EntityId> created;
    created.reserve(count);
    for (const auto& item : list) {
        ECS::EntityId e = createEntity(item.name);
        world_.add<ECS::Transform2D>(e, item.tr);
        if (item.hasSprite) {
            world_.add<ECS::SpriteComponent>(e, item.sp);
        }
        if (item.hasCamera) {
            world_.add<ECS::CameraComponent>(e, item.cam);
        }
        if (item.hasTags) {
            world_.add<ECS::TagComponent>(e, item.tag);
        }
        if (item.hasRigidBody) {
            world_.add<Physics2D::RigidBody2DComponent>(e, item.rb);
        }
        if (item.hasTransform3D) {
            world_.add<ECS::Transform3D>(e, item.tr3);
        }
        if (item.hasMesh3D) {
            world_.add<ECS::MeshRenderer3DComponent>(e, item.mr3);
        }
        if (item.hasCam3D) {
            world_.add<ECS::Camera3DComponent>(e, item.cam3);
        }
        if (item.hasLight3D) {
            world_.add<ECS::Light3DComponent>(e, item.l3);
        }
        if (item.hasRigidBody3D) {
            world_.add<Physics3D::RigidBody3DComponent>(e, item.rb3);
        }
        if (item.hasAudio3D) {
            world_.add<ECS::AudioSource3DComponent>(e, item.aud3);
        }
        created.push_back(e);
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::int32_t p = list[i].parent;
        if (p >= 0 && static_cast<std::size_t>(p) < created.size()) {
            (void)setParent(created[i], created[static_cast<std::size_t>(p)]);
        }
    }
    updateTransforms();
    return Result<void>::ok();
}

std::string escapeQuoted(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        if (ch == '\\') out.append("\\\\");
        else if (ch == '"') out.append("\\\"");
        else if (ch == '\n') out.append("\\n");
        else if (ch == '\r') {}
        else out.push_back(ch);
    }
    return out;
}

bool parseQuotedAfter(std::string_view line, std::size_t quoteStart, std::string& out, std::size_t& afterQuote) {
    out.clear();
    std::size_t i = quoteStart + 1;
    while (i < line.size()) {
        const char ch = line[i];
        if (ch == '\\' && i + 1 < line.size()) {
            const char next = line[i + 1];
            if (next == 'n') out.push_back('\n');
            else out.push_back(next);
            i += 2;
            continue;
        }
        if (ch == '"') {
            afterQuote = i + 1;
            return true;
        }
        out.push_back(ch);
        ++i;
    }
    return false;
}

} // namespace Matrix
