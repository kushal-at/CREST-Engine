#include "matrix/frostcrest/frost_effect.hpp"

#include <algorithm>
#include <cstdio>
#include <sstream>

namespace Matrix::FrostCrest {

namespace {

std::string escapeJson(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4u);
    for (char ch : s) {
        if (ch == '"' || ch == '\\') out.push_back('\\');
        out.push_back(ch);
    }
    return out;
}

bool extractString(const std::string& obj, const char* key, std::string& out) {
    const std::string pat = std::string("\"") + key + "\"";
    const auto p = obj.find(pat);
    if (p == std::string::npos) return false;
    const auto q1 = obj.find('"', obj.find(':', p) + 1u);
    if (q1 == std::string::npos) return false;
    const auto q2 = obj.find('"', q1 + 1u);
    if (q2 == std::string::npos) return false;
    out = obj.substr(q1 + 1u, q2 - q1 - 1u);
    return true;
}

bool extractDouble(const std::string& obj, const char* key, double& out) {
    const std::string pat = std::string("\"") + key + "\"";
    const auto p = obj.find(pat);
    if (p == std::string::npos) return false;
    const auto c = obj.find(':', p);
    if (c == std::string::npos) return false;
    try {
        out = std::stod(obj.substr(c + 1u));
        return true;
    } catch (...) {
        return false;
    }
}

ColorGradient4 makeSolidFadeGradient(Color peak, Color endCol) noexcept {
    ColorGradient4 g;
    g.colors = {peak, peak, Color::lerp(peak, endCol, 0.55f), endCol};
    g.stops = {0.0f, 0.18f, 0.65f, 1.0f};
    return g;
}

} // namespace

std::string EffectAsset::toJson() const {
    std::ostringstream ss;
    ss << "{\n"
       << "  \"schemaVersion\": " << schemaVersion << ",\n"
       << "  \"name\": \"" << escapeJson(name) << "\",\n"
       << "  \"defaultBoundingRadius\": " << defaultBoundingRadius << ",\n"
       << "  \"nodes\": [\n";
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const auto& n = nodes[i];
        ss << "    {\n"
           << "      \"name\": \"" << escapeJson(n.name) << "\",\n"
           << "      \"parentIndex\": " << n.parentIndex << ",\n"
           << "      \"kind\": " << static_cast<int>(n.kind) << ",\n"
           << "      \"billboard\": " << static_cast<int>(n.billboard) << ",\n"
           << "      \"blendMode\": " << static_cast<int>(n.blendMode) << ",\n"
           << "      \"spawnRate\": " << n.spawnRate << ",\n"
           << "      \"burstCount\": " << n.burstCount << ",\n"
           << "      \"maxInstances\": " << n.maxInstances << ",\n"
           << "      \"emitterDurationSec\": " << n.emitterDurationSec << ",\n"
           << "      \"lifeMin\": " << n.lifetimeSec.min << ",\n"
           << "      \"lifeMax\": " << n.lifetimeSec.max << ",\n"
           << "      \"spawnShape\": " << static_cast<int>(n.spawnShape) << ",\n"
           << "      \"emissiveGain\": " << n.emissiveGain << ",\n"
           << "      \"scaleStartX\": " << n.scaleStart.x << ",\n"
           << "      \"scaleEndX\": " << n.scaleEnd.x << "\n"
           << "    }" << (i + 1u < nodes.size() ? "," : "") << "\n";
    }
    ss << "  ]\n}\n";
    return ss.str();
}

bool EffectAsset::fromJson(const std::string& jsonText, EffectAsset& outAsset) {
    EffectAsset res;
    double ver = 1.0;
    if (!extractDouble(jsonText, "schemaVersion", ver) || !extractString(jsonText, "name", res.name)) {
        return false;
    }
    res.schemaVersion = static_cast<std::uint32_t>(ver);
    double br = 4.0;
    if (extractDouble(jsonText, "defaultBoundingRadius", br)) {
        res.defaultBoundingRadius = static_cast<float>(br);
    }

    const auto arrStart = jsonText.find("\"nodes\"");
    if (arrStart != std::string::npos) {
        std::size_t pos = jsonText.find('{', arrStart);
        while (pos != std::string::npos) {
            const auto end = jsonText.find('}', pos);
            if (end == std::string::npos) break;
            const std::string obj = jsonText.substr(pos, end - pos + 1u);
            EffectNodeDesc node;
            (void)extractString(obj, "name", node.name);
            double v = 0.0;
            if (extractDouble(obj, "parentIndex", v)) node.parentIndex = static_cast<std::int32_t>(v);
            if (extractDouble(obj, "kind", v)) node.kind = static_cast<EffectNodeKind>(static_cast<int>(v));
            if (extractDouble(obj, "billboard", v)) node.billboard = static_cast<BillboardMode>(static_cast<int>(v));
            if (extractDouble(obj, "blendMode", v)) node.blendMode = static_cast<RHI::BlendMode>(static_cast<int>(v));
            if (extractDouble(obj, "spawnRate", v)) node.spawnRate = static_cast<float>(v);
            if (extractDouble(obj, "burstCount", v)) node.burstCount = static_cast<std::uint32_t>(v);
            if (extractDouble(obj, "maxInstances", v)) node.maxInstances = static_cast<std::uint32_t>(v);
            if (extractDouble(obj, "emitterDurationSec", v)) node.emitterDurationSec = static_cast<float>(v);
            if (extractDouble(obj, "lifeMin", v)) node.lifetimeSec.min = static_cast<float>(v);
            if (extractDouble(obj, "lifeMax", v)) node.lifetimeSec.max = static_cast<float>(v);
            if (extractDouble(obj, "spawnShape", v)) node.spawnShape = static_cast<SpawnShape>(static_cast<int>(v));
            if (extractDouble(obj, "emissiveGain", v)) node.emissiveGain = static_cast<float>(v);
            if (extractDouble(obj, "scaleStartX", v)) {
                const float s = static_cast<float>(v);
                node.scaleStart = {s, s, s};
            }
            if (extractDouble(obj, "scaleEndX", v)) {
                const float s = static_cast<float>(v);
                node.scaleEnd = {s, s, s};
            }
            res.nodes.push_back(std::move(node));
            pos = jsonText.find('{', end + 1u);
        }
    }
    if (res.nodes.empty()) {
        return false;
    }
    outAsset = std::move(res);
    return true;
}

EffectAsset EffectAsset::makePreset(FrostPreset preset, Color tint) {
    EffectAsset fx;
    auto mulTint = [tint](Color c) -> Color {
        return {c.r * tint.r, c.g * tint.g, c.b * tint.b, c.a * tint.a};
    };

    switch (preset) {
    case FrostPreset::MuzzleFlash: {
        fx.name = "MuzzleFlash";
        fx.defaultBoundingRadius = 1.6f;

        EffectNodeDesc core;
        core.name = "FlashCore";
        core.kind = EffectNodeKind::Sprite;
        core.billboard = BillboardMode::CameraFacing;
        core.blendMode = RHI::BlendMode::Additive;
        core.spawnRate = 0.0f;
        core.burstCount = 2u;
        core.emitterDurationSec = 0.1f;
        core.lifetimeSec = {0.06f, 0.09f};
        core.scaleStart = {0.26f, 0.26f, 0.26f};
        core.scaleEnd = {0.04f, 0.04f, 0.04f};
        core.emissiveGain = 3.2f;
        core.colorGradient = makeSolidFadeGradient(mulTint(Color::fromRgba8(255, 220, 125)),
                                                   mulTint(Color::fromRgba8(255, 110, 25, 0)));

        EffectNodeDesc sparks;
        sparks.name = "BarrelSparks";
        sparks.kind = EffectNodeKind::Sprite;
        sparks.billboard = BillboardMode::VelocityStretched;
        sparks.blendMode = RHI::BlendMode::Additive;
        sparks.spawnRate = 0.0f;
        sparks.burstCount = 8u;
        sparks.emitterDurationSec = 0.12f;
        sparks.lifetimeSec = {0.10f, 0.18f};
        sparks.spawnShape = SpawnShape::Cone;
        sparks.coneAngleRad = 0.35f;
        sparks.initialSpeed = 7.5f;
        sparks.speedJitter = 3.5f;
        sparks.scaleStart = {0.035f, 0.035f, 0.035f};
        sparks.scaleEnd = {0.008f, 0.008f, 0.008f};
        sparks.stretchLengthFactor = 0.025f;
        sparks.emissiveGain = 3.0f;
        sparks.colorGradient = makeSolidFadeGradient(mulTint(Color::fromRgba8(255, 210, 95)),
                                                     mulTint(Color::fromRgba8(255, 90, 20, 0)));
        ForceFieldDesc drag{ForceFieldKind::Drag, {}, 0.0f, 0.0f, 50.0f, 6.0f};
        sparks.forceFields.push_back(drag);

        fx.nodes.push_back(std::move(core));
        fx.nodes.push_back(std::move(sparks));
        break;
    }

    case FrostPreset::ImpactSparks: {
        fx.name = "ImpactSparks";
        fx.defaultBoundingRadius = 3.0f;

        EffectNodeDesc sparks;
        sparks.name = "HotSparks";
        sparks.kind = EffectNodeKind::Sprite;
        sparks.billboard = BillboardMode::VelocityStretched;
        sparks.blendMode = RHI::BlendMode::Additive;
        sparks.spawnRate = 0.0f;
        sparks.burstCount = 14u;
        sparks.emitterDurationSec = 0.1f;
        sparks.lifetimeSec = {0.18f, 0.38f};
        sparks.spawnShape = SpawnShape::Sphere;
        sparks.spawnRadius = {0.02f, 0.06f};
        sparks.initialSpeed = 6.2f;
        sparks.speedJitter = 3.2f;
        sparks.scaleStart = {0.045f, 0.045f, 0.045f};
        sparks.scaleEnd = {0.01f, 0.01f, 0.01f};
        sparks.stretchLengthFactor = 0.04f;
        sparks.emissiveGain = 3.4f;
        sparks.colorGradient = makeSolidFadeGradient(mulTint(Color::fromRgba8(255, 230, 145)),
                                                     mulTint(Color::fromRgba8(255, 95, 30, 0)));
        sparks.forceFields.push_back({ForceFieldKind::Gravity, {0.0f, -15.0f, 0.0f}, 1.0f});
        sparks.collision.enabled = true;
        sparks.collision.useExternalRaycast = true;
        sparks.collision.bounce = 0.58f;
        sparks.collision.friction = 0.2f;

        EffectNodeDesc puff;
        puff.name = "ImpactDust";
        puff.kind = EffectNodeKind::Sprite;
        puff.billboard = BillboardMode::CameraFacing;
        puff.blendMode = RHI::BlendMode::AlphaBlend;
        puff.spawnRate = 0.0f;
        puff.burstCount = 4u;
        puff.emitterDurationSec = 0.1f;
        puff.lifetimeSec = {0.26f, 0.45f};
        puff.spawnShape = SpawnShape::Sphere;
        puff.spawnRadius = {0.02f, 0.14f};
        puff.initialSpeed = 1.4f;
        puff.scaleStart = {0.18f, 0.18f, 0.18f};
        puff.scaleEnd = {0.55f, 0.55f, 0.55f};
        puff.emissiveGain = 0.7f;
        puff.colorGradient = makeSolidFadeGradient(Color::fromRgba8(170, 165, 158, 175),
                                                   Color::fromRgba8(120, 118, 115, 0));

        fx.nodes.push_back(std::move(sparks));
        fx.nodes.push_back(std::move(puff));
        break;
    }

    case FrostPreset::HeadshotCrit: {
        fx.name = "HeadshotCrit";
        fx.defaultBoundingRadius = 3.2f;

        EffectNodeDesc ring;
        ring.name = "CritShockRing";
        ring.kind = EffectNodeKind::Ring;
        ring.blendMode = RHI::BlendMode::Additive;
        ring.spawnRate = 0.0f;
        ring.burstCount = 1u;
        ring.emitterDurationSec = 0.1f;
        ring.lifetimeSec = {0.28f, 0.28f};
        ring.ring.innerRadiusStart = 0.08f;
        ring.ring.innerRadiusEnd = 0.72f;
        ring.ring.outerRadiusStart = 0.18f;
        ring.ring.outerRadiusEnd = 0.92f;
        ring.ring.segments = 24u;
        ring.emissiveGain = 3.8f;
        ring.colorGradient = makeSolidFadeGradient(mulTint(Color::fromRgba8(255, 70, 92)),
                                                   mulTint(Color::fromRgba8(255, 40, 60, 0)));

        EffectNodeDesc burst;
        burst.name = "CritSparks";
        burst.kind = EffectNodeKind::Sprite;
        burst.billboard = BillboardMode::VelocityStretched;
        burst.blendMode = RHI::BlendMode::Additive;
        burst.spawnRate = 0.0f;
        burst.burstCount = 18u;
        burst.emitterDurationSec = 0.1f;
        burst.lifetimeSec = {0.24f, 0.48f};
        burst.spawnShape = SpawnShape::Sphere;
        burst.initialSpeed = 8.0f;
        burst.speedJitter = 3.5f;
        burst.scaleStart = {0.06f, 0.06f, 0.06f};
        burst.scaleEnd = {0.01f, 0.01f, 0.01f};
        burst.stretchLengthFactor = 0.055f;
        burst.emissiveGain = 3.6f;
        burst.colorGradient = makeSolidFadeGradient(mulTint(Color::fromRgba8(255, 95, 115)),
                                                    mulTint(Color::fromRgba8(255, 35, 55, 0)));
        burst.forceFields.push_back({ForceFieldKind::Gravity, {0.0f, -12.0f, 0.0f}, 1.0f});

        fx.nodes.push_back(std::move(ring));
        fx.nodes.push_back(std::move(burst));
        break;
    }

    case FrostPreset::SmokePlume: {
        fx.name = "SmokePlume";
        fx.defaultBoundingRadius = 5.0f;

        EffectNodeDesc puffs;
        puffs.name = "CurlSmoke";
        puffs.kind = EffectNodeKind::Sprite;
        puffs.billboard = BillboardMode::CameraFacing;
        puffs.blendMode = RHI::BlendMode::AlphaBlend;
        puffs.spawnRate = 28.0f;
        puffs.burstCount = 24u;
        puffs.maxInstances = 160u;
        puffs.emitterDurationSec = 8.0f;
        puffs.lifetimeSec = {1.35f, 2.2f};
        puffs.spawnShape = SpawnShape::Sphere;
        puffs.spawnRadius = {0.4f, 2.45f};
        puffs.initialSpeed = 0.8f;
        puffs.speedJitter = 0.5f;
        puffs.scaleEasing = EasingKind::EaseOutQuad;
        puffs.scaleStart = {1.15f, 1.15f, 1.15f};
        puffs.scaleEnd = {2.15f, 2.15f, 2.15f};
        puffs.angularVelocityDeg = {{-28.0f, -28.0f, -35.0f}, {28.0f, 28.0f, 35.0f}};
        puffs.emissiveGain = 0.55f;
        puffs.colorGradient = makeSolidFadeGradient(mulTint(Color::fromRgba8(38, 58, 74, 215)),
                                                    mulTint(Color::fromRgba8(22, 34, 46, 0)));
        puffs.forceFields.push_back({ForceFieldKind::Turbulence, {0.0f, 0.35f, 0.0f}, 2.1f, 0.0f, 50.0f, 0.0f, 0.45f, 99u});
        puffs.forceFields.push_back({ForceFieldKind::Drag, {}, 0.0f, 0.0f, 50.0f, 1.8f});

        EffectNodeDesc halo;
        halo.name = "SmokeRimRing";
        halo.kind = EffectNodeKind::Ring;
        halo.blendMode = RHI::BlendMode::Additive;
        halo.spawnRate = 2.0f;
        halo.burstCount = 1u;
        halo.emitterDurationSec = 8.0f;
        halo.lifetimeSec = {0.9f, 0.9f};
        halo.ring.innerRadiusStart = 2.6f;
        halo.ring.innerRadiusEnd = 3.0f;
        halo.ring.outerRadiusStart = 2.85f;
        halo.ring.outerRadiusEnd = 3.15f;
        halo.emissiveGain = 0.85f;
        halo.colorGradient = makeSolidFadeGradient(mulTint(Color::fromRgba8(65, 220, 225, 140)),
                                                   mulTint(Color::fromRgba8(45, 180, 200, 0)));

        fx.nodes.push_back(std::move(puffs));
        fx.nodes.push_back(std::move(halo));
        break;
    }

    case FrostPreset::FlashbangNova: {
        fx.name = "FlashbangNova";
        fx.defaultBoundingRadius = 6.0f;

        EffectNodeDesc wave;
        wave.name = "FlashWave";
        wave.kind = EffectNodeKind::Ring;
        wave.blendMode = RHI::BlendMode::Additive;
        wave.spawnRate = 0.0f;
        wave.burstCount = 2u;
        wave.emitterDurationSec = 0.1f;
        wave.lifetimeSec = {0.35f, 0.45f};
        wave.ring.innerRadiusStart = 0.1f;
        wave.ring.innerRadiusEnd = 3.2f;
        wave.ring.outerRadiusStart = 0.35f;
        wave.ring.outerRadiusEnd = 3.8f;
        wave.emissiveGain = 4.2f;
        wave.colorGradient = makeSolidFadeGradient(mulTint(Color::fromRgba8(160, 245, 255)),
                                                   mulTint(Color::fromRgba8(90, 210, 255, 0)));

        EffectNodeDesc star;
        star.name = "FlashCore";
        star.kind = EffectNodeKind::Sprite;
        star.blendMode = RHI::BlendMode::Additive;
        star.spawnRate = 0.0f;
        star.burstCount = 3u;
        star.emitterDurationSec = 0.1f;
        star.lifetimeSec = {0.22f, 0.28f};
        star.scaleStart = {1.5f, 1.5f, 1.5f};
        star.scaleEnd = {0.1f, 0.1f, 0.1f};
        star.emissiveGain = 4.5f;
        star.colorGradient = makeSolidFadeGradient(Color::fromRgba8(230, 250, 255),
                                                   Color::fromRgba8(120, 225, 255, 0));

        fx.nodes.push_back(std::move(wave));
        fx.nodes.push_back(std::move(star));
        break;
    }

    case FrostPreset::SonarPulse: {
        fx.name = "SonarPulse";
        fx.defaultBoundingRadius = 40.0f;

        EffectNodeDesc wave;
        wave.name = "SonarSweep";
        wave.kind = EffectNodeKind::Ring;
        wave.blendMode = RHI::BlendMode::Additive;
        wave.spawnRate = 0.0f;
        wave.burstCount = 1u;
        wave.emitterDurationSec = 0.2f;
        wave.lifetimeSec = {1.65f, 1.65f};
        wave.ring.innerRadiusStart = 0.5f;
        wave.ring.innerRadiusEnd = 36.0f;
        wave.ring.outerRadiusStart = 1.2f;
        wave.ring.outerRadiusEnd = 38.5f;
        wave.ring.segments = 40u;
        wave.ring.easing = EasingKind::Linear;
        wave.emissiveGain = 3.2f;
        wave.colorGradient = makeSolidFadeGradient(mulTint(Color::fromRgba8(75, 245, 225)),
                                                   mulTint(Color::fromRgba8(40, 195, 235, 0)));
        fx.nodes.push_back(std::move(wave));
        break;
    }

    case FrostPreset::SwordSlash: {
        fx.name = "SwordSlash";
        fx.defaultBoundingRadius = 3.5f;

        EffectNodeDesc trail;
        trail.name = "SlashRibbon";
        trail.kind = EffectNodeKind::Track;
        trail.blendMode = RHI::BlendMode::Additive;
        trail.spawnRate = 90.0f;
        trail.burstCount = 2u;
        trail.emitterDurationSec = 0.25f;
        trail.lifetimeSec = {0.22f, 0.26f};
        trail.spawnShape = SpawnShape::Circle;
        trail.spawnRadius = {0.9f, 0.9f};
        trail.ribbonWidth = 0.32f;
        trail.emissiveGain = 3.2f;
        trail.colorGradient = makeSolidFadeGradient(mulTint(Color::fromRgba8(120, 240, 255)),
                                                    mulTint(Color::fromRgba8(40, 140, 255, 0)));
        fx.nodes.push_back(std::move(trail));
        break;
    }

    case FrostPreset::FrostNova: {
        fx.name = "FrostNova";
        fx.defaultBoundingRadius = 8.0f;

        EffectNodeDesc ring;
        ring.name = "IceWave";
        ring.kind = EffectNodeKind::Ring;
        ring.blendMode = RHI::BlendMode::Additive;
        ring.spawnRate = 0.0f;
        ring.burstCount = 2u;
        ring.emitterDurationSec = 0.2f;
        ring.lifetimeSec = {0.75f, 0.95f};
        ring.ring.innerRadiusStart = 0.2f;
        ring.ring.innerRadiusEnd = 5.2f;
        ring.ring.outerRadiusStart = 0.55f;
        ring.ring.outerRadiusEnd = 6.2f;
        ring.ring.segments = 32u;
        ring.emissiveGain = 3.0f;
        ring.colorGradient = makeSolidFadeGradient(mulTint(Color::fromRgba8(135, 235, 255)),
                                                   mulTint(Color::fromRgba8(65, 165, 255, 0)));

        EffectNodeDesc mist;
        mist.name = "FrostVortex";
        mist.kind = EffectNodeKind::Sprite;
        mist.blendMode = RHI::BlendMode::Additive;
        mist.spawnRate = 0.0f;
        mist.burstCount = 48u;
        mist.emitterDurationSec = 0.3f;
        mist.lifetimeSec = {0.8f, 1.5f};
        mist.spawnShape = SpawnShape::Circle;
        mist.spawnRadius = {0.3f, 1.6f};
        mist.initialSpeed = 4.2f;
        mist.scaleStart = {0.22f, 0.22f, 0.22f};
        mist.scaleEnd = {0.02f, 0.02f, 0.02f};
        mist.emissiveGain = 2.6f;
        mist.colorGradient = makeSolidFadeGradient(mulTint(Color::fromRgba8(180, 245, 255)),
                                                   mulTint(Color::fromRgba8(80, 190, 255, 0)));
        mist.forceFields.push_back({ForceFieldKind::Vortex, {0.0f, 1.0f, 0.0f}, 6.5f});
        mist.forceFields.push_back({ForceFieldKind::Turbulence, {}, 2.5f, 0.0f, 50.0f, 0.0f, 0.5f, 77u});

        fx.nodes.push_back(std::move(ring));
        fx.nodes.push_back(std::move(mist));
        break;
    }
    }
    return fx;
}

} // namespace Matrix::FrostCrest
