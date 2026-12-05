#include "matrix/ui/ui_assets.hpp"

#include "relay_atlas.hpp"
#include "ui_asset_path.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace Matrix::UI {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

float sdCircle(Vec2 p, Vec2 c, float r) noexcept {
    return (p - c).length() - r;
}

float sdBox(Vec2 p, Vec2 c, Vec2 b) noexcept {
    const Vec2 d{std::abs(p.x - c.x) - b.x, std::abs(p.y - c.y) - b.y};
    const float out = Vec2{std::max(d.x, 0.0f), std::max(d.y, 0.0f)}.length();
    return out + std::min(std::max(d.x, d.y), 0.0f);
}

float sdRoundBox(Vec2 p, Vec2 c, Vec2 b, float r) noexcept {
    return sdBox(p, c, {std::max(0.0f, b.x - r), std::max(0.0f, b.y - r)}) - r;
}

float sdSegment(Vec2 p, Vec2 a, Vec2 b, float r) noexcept {
    const Vec2 pa = p - a;
    const Vec2 ba = b - a;
    const float h = std::clamp(Vec2::dot(pa, ba) / std::max(1e-6f, ba.lengthSq()), 0.0f, 1.0f);
    return (pa - ba * h).length() - r;
}

float sdTriangle(Vec2 p, Vec2 p0, Vec2 p1, Vec2 p2) noexcept {
    const Vec2 e0 = p1 - p0, e1 = p2 - p1, e2 = p0 - p2;
    const Vec2 v0 = p - p0,  v1 = p - p1,  v2 = p - p2;
    const Vec2 pq0 = v0 - e0 * std::clamp(Vec2::dot(v0, e0) / std::max(1e-6f, e0.lengthSq()), 0.0f, 1.0f);
    const Vec2 pq1 = v1 - e1 * std::clamp(Vec2::dot(v1, e1) / std::max(1e-6f, e1.lengthSq()), 0.0f, 1.0f);
    const Vec2 pq2 = v2 - e2 * std::clamp(Vec2::dot(v2, e2) / std::max(1e-6f, e2.lengthSq()), 0.0f, 1.0f);
    const float s = (e0.x * e2.y - e0.y * e2.x >= 0.0f) ? 1.0f : -1.0f;
    const float d0 = pq0.lengthSq(), s0 = s * (v0.x * e0.y - v0.y * e0.x);
    const float d1 = pq1.lengthSq(), s1 = s * (v1.x * e1.y - v1.y * e1.x);
    const float d2 = pq2.lengthSq(), s2 = s * (v2.x * e2.y - v2.y * e2.x);
    const float dMin = std::min({d0, d1, d2});
    const float sMin = std::min({s0, s1, s2});
    return -std::sqrt(dMin) * (sMin > 0.0f ? 1.0f : -1.0f);
}

float sdStar5(Vec2 p, float rOuter, float rInner) noexcept {
    float distance = 10.0f;
    bool inside = false;
    for (int i = 0; i < 10; ++i) {
        const float a = -kPi * 0.5f + static_cast<float>(i) * kPi / 5.0f;
        const float b = a + kPi / 5.0f;
        const float ra = (i % 2 == 0) ? rOuter : rInner;
        const float rb = (i % 2 == 0) ? rInner : rOuter;
        const Vec2 v{std::cos(a) * ra, std::sin(a) * ra};
        const Vec2 w{std::cos(b) * rb, std::sin(b) * rb};
        distance = std::min(distance, sdSegment(p, v, w, 0.0f));
        if ((v.y > p.y) != (w.y > p.y) &&
            p.x < (w.x - v.x) * (p.y - v.y) / (w.y - v.y) + v.x) inside = !inside;
    }
    return inside ? -distance : distance;
}

float sdHeart(Vec2 p) noexcept {
    p.y = -p.y + 0.45f;
    p.x = std::abs(p.x);
    if (p.y + p.x > 1.0f) {
        return Vec2{p.x - 0.25f, p.y - 0.75f}.length() - 0.35355339f;
    }
    const float d1 = Vec2{p.x, p.y - 1.0f}.lengthSq();
    const float m = std::max(p.x + p.y, 0.0f) * 0.5f;
    const float d2 = Vec2{p.x - m, p.y - m}.lengthSq();
    return std::sqrt(std::min(d1, d2)) * ((p.x - p.y) >= 0.0f ? 1.0f : -1.0f);
}

// Evaluates signed distance (in normalized [-1..1] icon coords) and optional shade factor [0..1]
std::pair<float, float> evalIconSdf(UIAssetIcon icon, Vec2 p) noexcept {
    float d = 1.0f;
    float shade = 1.0f - std::clamp((p.y + 0.8f) * 0.14f, 0.0f, 0.24f);

    switch (icon) {
    case UIAssetIcon::Crosshair: {
        const float ring = std::abs(sdCircle(p, {0.0f, 0.0f}, 0.52f)) - 0.075f;
        const float dot = sdCircle(p, {0.0f, 0.0f}, 0.10f);
        const float t1 = sdSegment(p, {-0.82f, 0.0f}, {-0.34f, 0.0f}, 0.065f);
        const float t2 = sdSegment(p, {0.34f, 0.0f}, {0.82f, 0.0f}, 0.065f);
        const float t3 = sdSegment(p, {0.0f, -0.82f}, {0.0f, -0.34f}, 0.065f);
        const float t4 = sdSegment(p, {0.0f, 0.34f}, {0.0f, 0.82f}, 0.065f);
        d = std::min({ring, dot, t1, t2, t3, t4});
        break;
    }
    case UIAssetIcon::Gear: {
        const float body = sdCircle(p, {0.0f, 0.0f}, 0.52f);
        const float hole = sdCircle(p, {0.0f, 0.0f}, 0.23f);
        float teeth = 1.0f;
        const float ang = std::atan2(p.y, p.x);
        const float rad = p.length();
        const float toothAng = std::fmod(ang + kTwoPi + (kPi / 8.0f), kTwoPi / 8.0f) - (kPi / 8.0f);
        const Vec2 rp{std::cos(toothAng) * rad, std::sin(toothAng) * rad};
        teeth = sdRoundBox(rp, {0.62f, 0.0f}, {0.16f, 0.115f}, 0.04f);
        d = std::max(std::min(body, teeth), -hole);
        break;
    }
    case UIAssetIcon::Shield: {
        const Vec2 sp{std::abs(p.x), p.y};
        const float top = sdRoundBox(sp, {0.0f, -0.22f}, {0.62f, 0.45f}, 0.08f);
        const float tri = sdTriangle(sp, {0.0f, 0.84f}, {0.62f, 0.12f}, {0.0f, 0.12f});
        const float crest = std::min(top, tri);
        const float innerSplit = (p.x > 0.02f) ? 0.84f : 1.0f;
        d = crest;
        shade *= innerSplit;
        break;
    }
    case UIAssetIcon::Play: {
        d = sdTriangle(p, {-0.46f, -0.64f}, {0.66f, 0.0f}, {-0.46f, 0.64f}) - 0.06f;
        break;
    }
    case UIAssetIcon::Speaker:
    case UIAssetIcon::Mute: {
        const float box = sdRoundBox(p, {-0.44f, 0.0f}, {0.20f, 0.26f}, 0.06f);
        const float cone = sdTriangle(p, {-0.44f, 0.0f}, {0.04f, -0.58f}, {0.04f, 0.58f}) - 0.04f;
        d = std::min(box, cone);
        if (icon == UIAssetIcon::Speaker) {
            const float a = std::abs(std::atan2(p.y, p.x + 0.02f));
            const float r = (p - Vec2{-0.02f, 0.0f}).length();
            if (a < 0.78f) {
                const float w1 = std::abs(r - 0.38f) - 0.06f;
                const float w2 = std::abs(r - 0.66f) - 0.06f;
                d = std::min({d, w1, w2});
            }
        } else {
            const float x1 = sdSegment(p, {0.22f, -0.30f}, {0.72f, 0.30f}, 0.065f);
            const float x2 = sdSegment(p, {0.72f, -0.30f}, {0.22f, 0.30f}, 0.065f);
            d = std::min({d, x1, x2});
        }
        break;
    }
    case UIAssetIcon::Lock: {
        const float body = sdRoundBox(p, {0.0f, 0.24f}, {0.54f, 0.44f}, 0.11f);
        const float shackle = std::max(
            std::abs(sdCircle(p, {0.0f, -0.22f}, 0.34f)) - 0.085f,
            p.y + 0.10f);
        const float keyTop = sdCircle(p, {0.0f, 0.18f}, 0.11f);
        const float keyStem = sdSegment(p, {0.0f, 0.20f}, {0.0f, 0.44f}, 0.055f);
        const float keyhole = std::min(keyTop, keyStem);
        d = std::max(std::min(body, shackle), -keyhole);
        break;
    }
    case UIAssetIcon::Trophy: {
        const float cup = sdRoundBox(p, {0.0f, -0.26f}, {0.42f, 0.40f}, 0.16f);
        const float stem = sdSegment(p, {0.0f, 0.14f}, {0.0f, 0.56f}, 0.09f);
        const float base = sdRoundBox(p, {0.0f, 0.64f}, {0.36f, 0.11f}, 0.05f);
        const float hL = std::abs(sdCircle(p, {-0.46f, -0.28f}, 0.20f)) - 0.055f;
        const float hR = std::abs(sdCircle(p, {0.46f, -0.28f}, 0.20f)) - 0.055f;
        d = std::min({cup, stem, base, hL, hR});
        break;
    }
    case UIAssetIcon::Star: {
        d = sdStar5({p.x, -p.y}, 0.78f, 0.35f) - 0.02f;
        if (p.x > 0.01f) shade *= 0.88f;
        break;
    }
    case UIAssetIcon::Check: {
        const float s1 = sdSegment(p, {-0.58f, 0.04f}, {-0.14f, 0.46f}, 0.11f);
        const float s2 = sdSegment(p, {-0.14f, 0.46f}, {0.62f, -0.44f}, 0.11f);
        d = std::min(s1, s2);
        break;
    }
    case UIAssetIcon::Warning: {
        const float tri = sdTriangle(p, {0.0f, -0.68f}, {0.72f, 0.58f}, {-0.72f, 0.58f}) - 0.08f;
        const float bar = sdSegment(p, {0.0f, -0.28f}, {0.0f, 0.14f}, 0.075f);
        const float dot = sdCircle(p, {0.0f, 0.36f}, 0.08f);
        d = std::max(tri, -std::min(bar, dot));
        break;
    }
    case UIAssetIcon::Search: {
        const float ring = std::abs(sdCircle(p, {-0.14f, -0.14f}, 0.40f)) - 0.085f;
        const float handle = sdSegment(p, {0.16f, 0.16f}, {0.68f, 0.68f}, 0.10f);
        d = std::min(ring, handle);
        break;
    }
    case UIAssetIcon::User: {
        const float head = sdCircle(p, {0.0f, -0.34f}, 0.28f);
        const float body = sdRoundBox(p, {0.0f, 0.42f}, {0.54f, 0.36f}, 0.28f);
        d = std::min(head, body);
        break;
    }
    case UIAssetIcon::Sword: {
        // 45-degree diagonal tactical blade
        const Vec2 rp{(p.x + p.y) * 0.7071f, (-p.x + p.y) * 0.7071f};
        const float blade = sdRoundBox(rp, {0.0f, -0.14f}, {0.10f, 0.56f}, 0.03f);
        const float tip = sdTriangle(rp, {0.0f, -0.88f}, {0.10f, -0.66f}, {-0.10f, -0.66f});
        const float guard = sdRoundBox(rp, {0.0f, 0.36f}, {0.32f, 0.065f}, 0.03f);
        const float hilt = sdSegment(rp, {0.0f, 0.40f}, {0.0f, 0.74f}, 0.06f);
        const float pommel = sdCircle(rp, {0.0f, 0.80f}, 0.09f);
        d = std::min({blade, tip, guard, hilt, pommel});
        if (rp.x > 0.0f) shade *= 0.82f;
        break;
    }
    case UIAssetIcon::Rifle: {
        // Stylized modern tactical carbine silhouette
        const float rec = sdRoundBox(p, {-0.04f, -0.04f}, {0.42f, 0.12f}, 0.04f);
        const float barrel = sdSegment(p, {0.34f, -0.06f}, {0.82f, -0.06f}, 0.045f);
        const float stock = sdTriangle(p, {-0.40f, -0.06f}, {-0.82f, 0.14f}, {-0.82f, -0.10f}) - 0.02f;
        const float grip = sdSegment(p, {-0.26f, 0.04f}, {-0.38f, 0.36f}, 0.065f);
        const float mag = sdSegment(p, {0.06f, 0.06f}, {0.16f, 0.42f}, 0.065f);
        const float optic = sdRoundBox(p, {-0.04f, -0.22f}, {0.18f, 0.06f}, 0.03f);
        d = std::min({rec, barrel, stock, grip, mag, optic});
        break;
    }
    case UIAssetIcon::Heart: {
        d = sdHeart(p * 1.15f) / 1.15f;
        break;
    }
    case UIAssetIcon::Bolt: {
        const float upper = sdTriangle(p, {0.14f, -0.78f}, {-0.38f, 0.08f}, {0.08f, 0.08f}) - 0.02f;
        const float lower = sdTriangle(p, {-0.14f, 0.78f}, {0.38f, -0.08f}, {-0.08f, -0.08f}) - 0.02f;
        d = std::min(upper, lower);
        break;
    }
    case UIAssetIcon::Compass: {
        const float outer = std::abs(sdCircle(p, {0.0f, 0.0f}, 0.68f)) - 0.07f;
        const float n1 = sdTriangle(p, {0.26f, -0.42f}, {0.10f, 0.10f}, {-0.10f, -0.10f});
        const float n2 = sdTriangle(p, {-0.26f, 0.42f}, {-0.10f, -0.10f}, {0.10f, 0.10f});
        d = std::min({outer, n1, n2});
        if (p.y > -p.x) shade *= 0.82f;
        break;
    }
    case UIAssetIcon::Layers: {
        const float l1 = sdRoundBox({p.x, p.y * 1.4f}, {0.0f, -0.45f}, {0.58f, 0.14f}, 0.04f);
        const float l2 = sdRoundBox({p.x, p.y * 1.4f}, {0.0f, 0.0f}, {0.58f, 0.14f}, 0.04f);
        const float l3 = sdRoundBox({p.x, p.y * 1.4f}, {0.0f, 0.45f}, {0.58f, 0.14f}, 0.04f);
        d = std::min({l1, l2, l3});
        break;
    }
    case UIAssetIcon::Close: {
        const float s1 = sdSegment(p, {-0.52f, -0.52f}, {0.52f, 0.52f}, 0.10f);
        const float s2 = sdSegment(p, {0.52f, -0.52f}, {-0.52f, 0.52f}, 0.10f);
        d = std::min(s1, s2);
        break;
    }
    default:
        break;
    }
    return {d, shade};
}

} // namespace

UIAssetPack::~UIAssetPack() {
    if (rendererAlive_ && !*rendererAlive_) {
        relayAtlas_ = {};
        iconAtlas_ = {};
        frameTactical_ = {};
        frameSculpted_ = {};
        keycapSkin_ = {};
        techPattern_ = {};
        radialGlow_ = {};
        backdropArt_ = {};
    }
}

void UIAssetPack::shutdown(Renderer2D* renderer) noexcept {
    if (renderer != nullptr && rendererAlive_ && *rendererAlive_) {
        renderer->destroyTexture(relayAtlas_);
        renderer->destroyTexture(iconAtlas_);
        renderer->destroyTexture(frameTactical_);
        renderer->destroyTexture(frameSculpted_);
        renderer->destroyTexture(keycapSkin_);
        renderer->destroyTexture(techPattern_);
        renderer->destroyTexture(radialGlow_);
        renderer->destroyTexture(backdropArt_);
    }
    relayAtlas_ = {};
    iconAtlas_ = {};
    frameTactical_ = {};
    frameSculpted_ = {};
    keycapSkin_ = {};
    techPattern_ = {};
    radialGlow_ = {};
    backdropArt_ = {};
    rendererAlive_.reset();
    boundRendererPtr_ = nullptr;
}

bool UIAssetPack::isBoundTo(const Renderer2D& renderer) const noexcept {
    return isValid() && boundRendererPtr_ == &renderer && rendererAlive_ && *rendererAlive_;
}

Result<void> UIAssetPack::initialize(Renderer2D& renderer) {
    shutdown(&renderer);
    rendererAlive_ = renderer.aliveToken();
    boundRendererPtr_ = &renderer;

    auto relay = renderer.loadTextureFromFile(relayAssetPath("runtime-atlas.png").string(), RHI::FilterMode::Linear);
    if (relay) relayAtlas_ = relay.value();

    // 1. 128x128 per-cell supersampled Icon Atlas (5x4 grid = 640x512)
    {
        constexpr std::uint32_t kCell = 96u;
        constexpr std::uint32_t kCols = 5u;
        constexpr std::uint32_t kRows = 4u;
        constexpr std::uint32_t kW = kCell * kCols;
        constexpr std::uint32_t kH = kCell * kRows;
        std::vector<std::uint8_t> px(static_cast<std::size_t>(kW) * kH * 4u, 0u);

        const std::uint32_t count = static_cast<std::uint32_t>(UIAssetIcon::Count);
        for (std::uint32_t idx = 0; idx < count; ++idx) {
            const auto icon = static_cast<UIAssetIcon>(idx);
            const std::uint32_t cx = (idx % kCols) * kCell;
            const std::uint32_t cy = (idx / kCols) * kCell;
            for (std::uint32_t y = 0; y < kCell; ++y) {
                for (std::uint32_t x = 0; x < kCell; ++x) {
                    float covSum = 0.0f;
                    float shadeSum = 0.0f;
                    // 2x2 subpixel supersampling + analytical SDF edge
                    for (int sy = 0; sy < 2; ++sy) {
                        for (int sx = 0; sx < 2; ++sx) {
                            const float fx = (static_cast<float>(x) + 0.25f + 0.5f * static_cast<float>(sx)) / static_cast<float>(kCell);
                            const float fy = (static_cast<float>(y) + 0.25f + 0.5f * static_cast<float>(sy)) / static_cast<float>(kCell);
                            const Vec2 np{fx * 2.15f - 1.075f, fy * 2.15f - 1.075f};
                            const auto [d, sh] = evalIconSdf(icon, np);
                            const float aa = 2.15f / static_cast<float>(kCell);
                            const float a = 1.0f - std::clamp((d + aa) / (2.0f * aa), 0.0f, 1.0f);
                            covSum += a;
                            shadeSum += sh * a;
                        }
                    }
                    const float alpha = covSum * 0.25f;
                    if (alpha > 0.002f) {
                        const float luma = std::clamp(shadeSum / covSum, 0.5f, 1.0f);
                        const std::uint8_t v = static_cast<std::uint8_t>(luma * 255.0f);
                        const std::uint8_t a8 = static_cast<std::uint8_t>(std::clamp(alpha * 255.0f, 0.0f, 255.0f));
                        const std::size_t off = (static_cast<std::size_t>(cy + y) * kW + (cx + x)) * 4u;
                        px[off + 0u] = v;
                        px[off + 1u] = v;
                        px[off + 2u] = v;
                        px[off + 3u] = a8;
                    }
                }
            }
        }
        auto r = renderer.createTextureFromRgba(kW, kH, px.data(), RHI::FilterMode::Linear, false);
        if (!r) return Result<void>::err(r.error());
        iconAtlas_ = r.value();
    }

    // 2. 96x96 9-slice FrameTactical: corner-only precision brackets + subtle chamfered bevel (zero boxy full border)
    {
        constexpr std::uint32_t kS = 96u;
        std::vector<std::uint8_t> px(static_cast<std::size_t>(kS) * kS * 4u, 0u);
        const float half = static_cast<float>(kS) * 0.5f;
        for (std::uint32_t y = 0; y < kS; ++y) {
            for (std::uint32_t x = 0; x < kS; ++x) {
                const float fx = static_cast<float>(x) + 0.5f - half;
                const float fy = static_cast<float>(y) + 0.5f - half;
                const Vec2 ap{std::abs(fx), std::abs(fy)};
                const float boxD = std::max(ap.x - (half - 2.0f), ap.y - (half - 2.0f));
                const float chamferD = ((ap.x - (half - 2.0f)) + (ap.y - (half - 2.0f)) + 10.0f) * 0.7071f;
                const float d = std::max(boxD, chamferD);
                const float cov = 1.0f - std::clamp(d + 0.5f, 0.0f, 1.0f);
                if (cov > 0.002f) {
                    const bool nearCorner = (ap.x > half - 22.0f || ap.y > half - 22.0f) &&
                                            ((ap.x > half - 22.0f) && (ap.y > half - 22.0f));
                    const bool isRim = (d > -2.4f);
                    const float rimGlow = (isRim && nearCorner) ? 0.92f : (isRim ? 0.14f : 0.0f);
                    const float bodyAlpha = cov * (isRim && nearCorner ? 0.95f : (isRim ? 0.35f : 0.84f));
                    const float topSheen = (fy < -half + 18.0f) ? 0.14f : 0.06f;
                    const float lum = std::clamp(topSheen + rimGlow * 0.85f, 0.0f, 1.0f);
                    const std::uint8_t c8 = static_cast<std::uint8_t>(lum * 255.0f);
                    const std::size_t off = (static_cast<std::size_t>(y) * kS + x) * 4u;
                    px[off + 0u] = c8;
                    px[off + 1u] = c8;
                    px[off + 2u] = static_cast<std::uint8_t>(std::min(255.0f, lum * 265.0f));
                    px[off + 3u] = static_cast<std::uint8_t>(std::clamp(bodyAlpha * 255.0f, 0.0f, 255.0f));
                }
            }
        }
        auto r = renderer.createTextureFromRgba(kS, kS, px.data(), RHI::FilterMode::Linear, false);
        if (!r) return Result<void>::err(r.error());
        frameTactical_ = r.value();
    }

    // 3. 96x96 9-slice FrameSculpted (Palworld-inspired rounded beveled plate with top metallic highlight)
    {
        constexpr std::uint32_t kS = 96u;
        std::vector<std::uint8_t> px(static_cast<std::size_t>(kS) * kS * 4u, 0u);
        const float half = static_cast<float>(kS) * 0.5f;
        for (std::uint32_t y = 0; y < kS; ++y) {
            for (std::uint32_t x = 0; x < kS; ++x) {
                const Vec2 p{static_cast<float>(x) + 0.5f - half, static_cast<float>(y) + 0.5f - half};
                const float d = sdRoundBox(p, {0.0f, 0.0f}, {half - 2.0f, half - 2.0f}, 14.0f);
                const float cov = 1.0f - std::clamp(d + 0.5f, 0.0f, 1.0f);
                if (cov > 0.002f) {
                    const float innerEdge = 1.0f - std::clamp(d + 2.5f, 0.0f, 1.0f);
                    const float rim = cov - innerEdge;
                    const float gradY = std::clamp(1.0f - (p.y + half) / static_cast<float>(kS), 0.0f, 1.0f);
                    const float topHighlight = (p.y < -half + 10.0f) ? rim * 1.15f : rim * 0.35f;
                    const float baseLum = 0.72f + gradY * 0.18f + topHighlight * 0.45f;
                    const std::uint8_t c8 = static_cast<std::uint8_t>(std::clamp(baseLum * 255.0f, 0.0f, 255.0f));
                    const std::size_t off = (static_cast<std::size_t>(y) * kS + x) * 4u;
                    px[off + 0u] = c8;
                    px[off + 1u] = c8;
                    px[off + 2u] = c8;
                    px[off + 3u] = static_cast<std::uint8_t>(std::clamp(cov * 235.0f, 0.0f, 255.0f));
                }
            }
        }
        auto r = renderer.createTextureFromRgba(kS, kS, px.data(), RHI::FilterMode::Linear, false);
        if (!r) return Result<void>::err(r.error());
        frameSculpted_ = r.value();
    }

    // 4. 64x64 Beveled Keycap Skin (dark anodized keycap face + crisp metallic top bevel & recessed skirt)
    {
        constexpr std::uint32_t kS = 64u;
        std::vector<std::uint8_t> px(static_cast<std::size_t>(kS) * kS * 4u, 0u);
        const float half = static_cast<float>(kS) * 0.5f;
        for (std::uint32_t y = 0; y < kS; ++y) {
            for (std::uint32_t x = 0; x < kS; ++x) {
                const Vec2 p{static_cast<float>(x) + 0.5f - half, static_cast<float>(y) + 0.5f - half};
                const float dOuter = sdRoundBox(p, {0.0f, 0.0f}, {half - 2.0f, half - 2.0f}, 9.0f);
                const float dTop = sdRoundBox(p, {0.0f, -2.5f}, {half - 6.0f, half - 7.0f}, 7.0f);
                const float cov = 1.0f - std::clamp(dOuter + 0.5f, 0.0f, 1.0f);
                if (cov > 0.002f) {
                    const float topMask = 1.0f - std::clamp(dTop + 0.5f, 0.0f, 1.0f);
                    const float topRim = (std::abs(dTop) < 1.8f && p.y < 0.0f) ? 0.52f : 0.0f;
                    const float outerRim = (dOuter > -2.2f) ? 0.30f : 0.0f;
                    const float lum = 0.14f + topMask * 0.14f + topRim + outerRim;
                    const std::uint8_t c8 = static_cast<std::uint8_t>(std::clamp(lum * 255.0f, 0.0f, 255.0f));
                    const std::size_t off = (static_cast<std::size_t>(y) * kS + x) * 4u;
                    px[off + 0u] = c8;
                    px[off + 1u] = c8;
                    px[off + 2u] = static_cast<std::uint8_t>(std::min(255.0f, c8 * 1.08f));
                    px[off + 3u] = static_cast<std::uint8_t>(std::clamp(cov * 250.0f, 0.0f, 255.0f));
                }
            }
        }
        auto r = renderer.createTextureFromRgba(kS, kS, px.data(), RHI::FilterMode::Linear, false);
        if (!r) return Result<void>::err(r.error());
        keycapSkin_ = r.value();
    }

    // 5. 64x64 Diagonal Tactical Carbon / Halftone Texture
    {
        constexpr std::uint32_t kS = 64u;
        std::vector<std::uint8_t> px(static_cast<std::size_t>(kS) * kS * 4u, 0u);
        for (std::uint32_t y = 0; y < kS; ++y) {
            for (std::uint32_t x = 0; x < kS; ++x) {
                const bool stripe = (((x + y) % 8u) < 2u);
                const bool dot = ((x % 16u == 0u) && (y % 16u == 0u));
                const std::uint8_t a = dot ? 26u : (stripe ? 10u : 0u);
                const std::size_t off = (static_cast<std::size_t>(y) * kS + x) * 4u;
                px[off + 0u] = 255u;
                px[off + 1u] = 255u;
                px[off + 2u] = 255u;
                px[off + 3u] = a;
            }
        }
        auto r = renderer.createTextureFromRgba(kS, kS, px.data(), RHI::FilterMode::Nearest, false);
        if (!r) return Result<void>::err(r.error());
        techPattern_ = r.value();
    }

    // 6. 128x128 Soft Radial Bloom Glow
    {
        constexpr std::uint32_t kS = 128u;
        std::vector<std::uint8_t> px(static_cast<std::size_t>(kS) * kS * 4u, 0u);
        const float half = static_cast<float>(kS) * 0.5f;
        for (std::uint32_t y = 0; y < kS; ++y) {
            for (std::uint32_t x = 0; x < kS; ++x) {
                const float dx = (static_cast<float>(x) + 0.5f - half) / half;
                const float dy = (static_cast<float>(y) + 0.5f - half) / half;
                const float r2 = dx * dx + dy * dy;
                const float g = std::exp(-r2 * 4.2f) * std::clamp(1.0f - std::sqrt(r2), 0.0f, 1.0f);
                const std::size_t off = (static_cast<std::size_t>(y) * kS + x) * 4u;
                px[off + 0u] = 255u;
                px[off + 1u] = 255u;
                px[off + 2u] = 255u;
                px[off + 3u] = static_cast<std::uint8_t>(std::clamp(g * 255.0f, 0.0f, 255.0f));
            }
        }
        auto r = renderer.createTextureFromRgba(kS, kS, px.data(), RHI::FilterMode::Linear, false);
        if (!r) return Result<void>::err(r.error());
        radialGlow_ = r.value();
    }

    // 7. 512x288 Layered Atmospheric Backdrop Artwork (sunset horizon + distant mountain silhouettes + city bokeh + grid)
    {
        constexpr std::uint32_t kW = 512u;
        constexpr std::uint32_t kH = 288u;
        std::vector<std::uint8_t> px(static_cast<std::size_t>(kW) * kH * 4u, 0u);
        for (std::uint32_t y = 0; y < kH; ++y) {
            const float v = static_cast<float>(y) / static_cast<float>(kH);
            for (std::uint32_t x = 0; x < kW; ++x) {
                const float u = static_cast<float>(x) / static_cast<float>(kW);

                // Base dusk sky gradient
                float r = 10.0f + 22.0f * v + 32.0f * std::exp(-((u - 0.68f) * (u - 0.68f) * 3.5f + (v - 0.42f) * (v - 0.42f) * 6.0f));
                float g = 14.0f + 24.0f * v + 18.0f * std::exp(-((u - 0.68f) * (u - 0.68f) * 3.5f + (v - 0.42f) * (v - 0.42f) * 6.0f));
                float b = 26.0f + 36.0f * (1.0f - v) + 28.0f * std::exp(-((u - 0.25f) * (u - 0.25f) * 4.0f + (v - 0.35f) * (v - 0.35f) * 4.0f));

                // Sun / atmospheric flare orb
                const float sunD = std::sqrt((u - 0.72f) * (u - 0.72f) * 2.2f + (v - 0.36f) * (v - 0.36f));
                const float halo = std::exp(-sunD * 5.2f);
                r += 165.0f * halo;
                g += 82.0f * halo;
                b += 92.0f * halo;

                // Layered distant mountain / skyline silhouettes
                const float m1 = 0.62f + 0.07f * std::sin(u * 6.5f) + 0.03f * std::cos(u * 17.0f);
                const float m2 = 0.74f + 0.05f * std::sin(u * 9.0f + 1.4f) + 0.02f * std::sin(u * 29.0f);
                if (v > m1) {
                    r *= 0.58f;
                    g *= 0.62f;
                    b *= 0.74f;
                }
                if (v > m2) {
                    r = r * 0.45f + 5.0f;
                    g = g * 0.45f + 7.0f;
                    b = b * 0.50f + 12.0f;
                }

                // Subtle diagonal cinematic light shaft
                const float beam = std::exp(-std::pow((u - 0.58f - (v - 0.2f) * 0.42f), 2.0f) * 38.0f) * (1.0f - v * 0.5f);
                r += 34.0f * beam;
                g += 42.0f * beam;
                b += 65.0f * beam;

                // Subtle left-side reading vignette for GTA-style borderless typography
                const float leftVignette = std::clamp(1.0f - (u * 1.45f), 0.0f, 1.0f);
                r *= (1.0f - leftVignette * 0.38f);
                g *= (1.0f - leftVignette * 0.38f);
                b *= (1.0f - leftVignette * 0.32f);

                const std::size_t off = (static_cast<std::size_t>(y) * kW + x) * 4u;
                px[off + 0u] = static_cast<std::uint8_t>(std::clamp(r, 0.0f, 255.0f));
                px[off + 1u] = static_cast<std::uint8_t>(std::clamp(g, 0.0f, 255.0f));
                px[off + 2u] = static_cast<std::uint8_t>(std::clamp(b, 0.0f, 255.0f));
                px[off + 3u] = 255u;
            }
        }
        auto r = renderer.createTextureFromRgba(kW, kH, px.data(), RHI::FilterMode::Linear, false);
        if (!r) return Result<void>::err(r.error());
        backdropArt_ = r.value();
    }

    return Result<void>::ok();
}

bool UIAssetPack::drawRelay(Renderer2D& renderer, std::string_view name, RectF rect,
                            Color tint, std::int16_t layer) const {
    if (!relayAtlas_.isValid()) return false;
    for (const auto& region : kRelayRegions) {
        if (region.name != name) continue;
        SpriteDesc sprite;
        sprite.texture = relayAtlas_;
        sprite.position = rect.center();
        sprite.size = {rect.width, rect.height};
        sprite.uv = {region.x / 2048, region.y / 2048, region.w / 2048, region.h / 2048};
        sprite.color = tint;
        sprite.layer = layer;
        renderer.drawSprite(sprite);
        return true;
    }
    return false;
}

void UIAssetPack::drawCitadel(Renderer2D& renderer, RectF bounds, float timeSeconds,
                               std::int16_t layer) const {
    // A deliberately composed architectural plate, in a 720 x 560 design space.
    // Faces share the sprite batch; painter ordering is explicit across structures.
    const float scale = std::min(bounds.width / 720.0f, bounds.height / 560.0f);
    const Vec2 origin{bounds.center().x + 28.0f * std::exp(-6.0f * timeSeconds) * scale,
                      bounds.center().y + 95.0f * scale};
    auto project = [&](float x, float z, float y) -> Vec2 {
        return origin + Vec2{(x - z) * 0.87f, (x + z) * 0.43f - y} * scale;
    };
    auto face = [&](Vec2 a, Vec2 b, Vec2 c, Vec2 d, Color color, std::int16_t l) {
        const Vec2 points[]{a, b, c, d};
        const Color colors[]{color, color, color, color};
        renderer.drawPolygonQuad(points, colors, l);
    };
    renderer.pushClipRect(bounds);
    // Survey grid, broken perimeter and registration marks.
    const Color grid = Color::fromRgba8(157, 177, 177, 32);
    for (int i = -6; i <= 6; ++i) {
        const float q = static_cast<float>(i) * 38.0f;
        renderer.drawLine(project(q, -235.0f, -22.0f), project(q, 235.0f, -22.0f), 1.0f, grid, layer);
        renderer.drawLine(project(-235.0f, q, -22.0f), project(235.0f, q, -22.0f), 1.0f, grid, layer);
    }
    std::int16_t plane = static_cast<std::int16_t>(layer + 1);
    auto block = [&](float x, float z, float width, float depth, float height, bool signal) {
        const Vec2 a = project(x, z, height), b = project(x + width, z, height);
        const Vec2 c = project(x + width, z + depth, height), d = project(x, z + depth, height);
        const Color roof = signal ? Color::fromRgba8(215, 99, 72) : Color::fromRgba8(190, 198, 187);
        const Color left = signal ? Color::fromRgba8(130, 49, 40) : Color::fromRgba8(75, 94, 99);
        const Color right = signal ? Color::fromRgba8(174, 64, 45) : Color::fromRgba8(114, 135, 136);
        face(d, c, project(x + width, z + depth, 0), project(x, z + depth, 0), left, plane);
        face(b, project(x + width, z, 0), project(x + width, z + depth, 0), c, right, plane);
        face(a, b, c, d, roof, plane);
        renderer.drawLine(a, b, 1.0f, Color::fromRgba8(238, 232, 209, 170), plane);
        renderer.drawLine(b, c, 1.0f, Color::fromRgba8(238, 232, 209, 120), plane);
        // Recessed roof, perimeter parapet and ventilation banks.
        if (width > 55 && depth > 50) {
            const Color roofInset = signal ? Color::fromRgba8(161, 72, 52) : Color::fromRgba8(131, 151, 148);
            face(project(x + 6, z + 6, height + 0.5f), project(x + width - 6, z + 6, height + 0.5f),
                 project(x + width - 6, z + depth - 6, height + 0.5f), project(x + 6, z + depth - 6, height + 0.5f), roofInset, plane);
            for (int vent = 0; vent < 4; ++vent) {
                const float vz = z + 14 + static_cast<float>(vent) * 6;
                renderer.drawLine(project(x + 12, vz, height + 1), project(x + width - 12, vz, height + 1),
                                  2.0f * scale, Color::fromRgba8(48, 68, 73, 130), plane);
            }
        }
        // Vertical facade ribs and inset entrance portals.
        if (height > 40) {
            for (float rx = x + 8; rx < x + width - 5; rx += 16) {
                renderer.drawLine(project(rx, z + depth, 8), project(rx, z + depth, height - 6),
                                  2.0f * scale, Color::fromRgba8(27, 48, 55, 130), plane);
            }
            face(project(x + width * 0.4f, z + depth + 0.1f, 0), project(x + width * 0.6f, z + depth + 0.1f, 0),
                 project(x + width * 0.6f, z + depth + 0.1f, 21), project(x + width * 0.4f, z + depth + 0.1f, 21),
                 Color::fromRgba8(25, 44, 51), plane);
        }
        // Inset facade slits make the silhouettes read as architecture.
        for (float y = 15.0f; y < height - 12.0f; y += 18.0f) {
            renderer.drawLine(project(x + width, z + 6, y), project(x + width, z + depth - 6, y),
                              2.0f * scale, Color::fromRgba8(26, 46, 54, 160), plane);
        }
        ++plane;
    };
    block(-180, -155, 350, 310, 12, false);
    block(-150, -125, 78, 65, 88, false);
    block(-36, -125, 78, 65, 138, false);
    block(80, -125, 56, 65, 102, false);
    block(-150, -28, 60, 145, 46, false);
    block(-42, -30, 80, 76, 188, true);
    block(82, -24, 54, 141, 61, false);
    block(-60, 90, 110, 42, 33, false);
    // Entrance steps and central signal mast.
    for (int i = 0; i < 5; ++i) {
        block(-30, 134 + static_cast<float>(i) * 9, 52, 9, 20 - static_cast<float>(i) * 3, false);
    }
    const auto detail = static_cast<std::int16_t>(layer + 20);
    const Vec2 mast = project(-2, 8, 188);
    renderer.drawLine(mast, mast + Vec2{0, -48} * scale, 2.0f, Color::fromRgba8(229, 220, 193), detail);
    const float pulse = 0.6f + 0.4f * std::sin(timeSeconds * 2.0f);
    renderer.drawCircle(mast + Vec2{0, -48} * scale, 3.0f * scale,
                        Color::fromRgba8(255, 117, 80).withAlpha(pulse), 16, detail);
    renderer.popClipRect();
}

RectF UIAssetPack::iconUv(UIAssetIcon icon) const noexcept {
    constexpr float kCols = 5.0f;
    constexpr float kRows = 4.0f;
    const std::uint32_t idx = std::min<std::uint32_t>(
        static_cast<std::uint32_t>(icon), static_cast<std::uint32_t>(UIAssetIcon::Count) - 1u);
    const float col = static_cast<float>(idx % 5u);
    const float row = static_cast<float>(idx / 5u);
    constexpr float kPad = 0.002f;
    return {
        col / kCols + kPad,
        row / kRows + kPad,
        1.0f / kCols - kPad * 2.0f,
        1.0f / kRows - kPad * 2.0f};
}

void UIAssetPack::drawIcon(Renderer2D& renderer,
                           UIAssetIcon icon,
                           Vec2 center,
                           float size,
                           Color tint,
                           std::int16_t layer,
                           bool dropShadow) const {
    constexpr const char* names[]{"icon_scope", "icon_settings", "icon_shield", "icon_chevron",
        "icon_sound", "icon_mute", "icon_lock", "icon_medal", "icon_flash", "icon_check",
        "icon_danger", "icon_eye", "icon_team", "weapon_knife", "weapon_rifle", "icon_health",
        "icon_dash", "icon_scan", "icon_smoke", "icon_close"};
    const auto index = static_cast<std::size_t>(icon);
    if (index < std::size(names) && drawRelay(renderer, names[index],
        {center.x - size * 0.5f, center.y - size * 0.5f, size, size}, tint, layer)) return;

    if (!iconAtlas_.isValid() || size <= 1.0f) return;
    const RectF uv = iconUv(icon);
    if (dropShadow) {
        SpriteDesc sh;
        sh.texture = iconAtlas_;
        sh.position = center + Vec2{1.0f, 2.0f};
        sh.size = {size, size};
        sh.origin = {0.5f, 0.5f};
        sh.uv = uv;
        sh.color = Color::fromRgba8(0, 0, 0, static_cast<std::uint8_t>(std::clamp(tint.a * 145.0f, 0.0f, 255.0f)));
        sh.layer = layer;
        renderer.drawSprite(sh);
    }
    SpriteDesc sd;
    sd.texture = iconAtlas_;
    sd.position = center;
    sd.size = {size, size};
    sd.origin = {0.5f, 0.5f};
    sd.uv = uv;
    sd.color = tint;
    sd.layer = static_cast<std::int16_t>(dropShadow ? (layer + 1) : layer);
    renderer.drawSprite(sd);
}

void UIAssetPack::drawTacticalFrame(Renderer2D& renderer,
                                    RectF rect,
                                    Color tint,
                                    std::int16_t layer) const {
    if (!frameTactical_.isValid()) return;
    NineSliceDesc d;
    d.texture = frameTactical_;
    d.rect = rect;
    d.borderLeft = 22.0f;
    d.borderRight = 22.0f;
    d.borderTop = 22.0f;
    d.borderBottom = 22.0f;
    d.color = tint;
    d.layer = layer;
    renderer.drawNineSlice(d);
}

void UIAssetPack::drawSculptedFrame(Renderer2D& renderer,
                                    RectF rect,
                                    Color tint,
                                    std::int16_t layer) const {
    if (!frameSculpted_.isValid()) return;
    NineSliceDesc d;
    d.texture = frameSculpted_;
    d.rect = rect;
    d.borderLeft = 20.0f;
    d.borderRight = 20.0f;
    d.borderTop = 20.0f;
    d.borderBottom = 20.0f;
    d.color = tint;
    d.layer = layer;
    renderer.drawNineSlice(d);
}

void UIAssetPack::drawKeycapSkin(Renderer2D& renderer,
                                 RectF rect,
                                 Color tint,
                                 std::int16_t layer) const {
    if (!keycapSkin_.isValid()) return;
    NineSliceDesc d;
    d.texture = keycapSkin_;
    d.rect = rect;
    d.borderLeft = 10.0f;
    d.borderRight = 10.0f;
    d.borderTop = 10.0f;
    d.borderBottom = 12.0f;
    d.color = tint;
    d.layer = layer;
    renderer.drawNineSlice(d);
}

} // namespace Matrix::UI
