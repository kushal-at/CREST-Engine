#include "matrix/ui/ui_font.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace Matrix::UI {

namespace {

constexpr std::uint32_t kAsciiStart = 32u;
constexpr std::uint32_t kAsciiEnd = 126u;
constexpr std::uint32_t kAsciiCount = kAsciiEnd - kAsciiStart + 1u;

#if defined(_WIN32)
std::wstring utf8ToWide(std::string_view s) {
    if (s.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}
#endif

struct RasterizedGlyph {
    std::uint32_t codepoint = 0;
    std::uint32_t w = 0;
    std::uint32_t h = 0;
    float bearingX = 0.0f;
    float bearingY = 0.0f;
    float advanceX = 0.0f;
    std::vector<std::uint8_t> alpha; // w * h
};

// Fallback smooth antialiased vector stroke glyph rasterizer for non-Win32 or missing system fonts.
void buildFallbackGlyph(std::uint32_t cp, float pixelSize, RasterizedGlyph& out) {
    out.codepoint = cp;
    const float h = std::max(10.0f, pixelSize * 0.72f);
    const float w = std::max(6.0f, h * 0.56f);
    if (cp == ' ') {
        out.w = 0;
        out.h = 0;
        out.advanceX = w * 0.65f;
        return;
    }
    const std::uint32_t gw = static_cast<std::uint32_t>(std::ceil(w)) + 2u;
    const std::uint32_t gh = static_cast<std::uint32_t>(std::ceil(h)) + 2u;
    out.w = gw;
    out.h = gh;
    out.bearingX = 1.0f;
    out.bearingY = h;
    out.advanceX = w + pixelSize * 0.14f;
    out.alpha.assign(static_cast<std::size_t>(gw) * gh, 0u);

    // Draw clean soft geometric rounded glyph block as safe fallback
    for (std::uint32_t y = 1; y + 1 < gh; ++y) {
        for (std::uint32_t x = 1; x + 1 < gw; ++x) {
            const bool border = (x == 1 || x + 2 == gw || y == 1 || y + 2 == gh);
            out.alpha[static_cast<std::size_t>(y) * gw + x] = border ? 220u : 80u;
        }
    }
}

} // namespace

UIFont::~UIFont() {
    if (atlas_.isValid() && rendererAlive_ && !*rendererAlive_) {
        atlas_ = {};
    }
}

void UIFont::shutdown(Renderer2D* renderer) noexcept {
    if (renderer != nullptr && atlas_.isValid() && rendererAlive_ && *rendererAlive_) {
        renderer->destroyTexture(atlas_);
    }
    atlas_ = {};
    rendererAlive_.reset();
    asciiGlyphs_.clear();
    ellipsisGlyph_ = {};
    kerning_.clear();
}

Result<void> UIFont::initialize(Renderer2D& renderer, const UIFontDesc& desc) {
    shutdown(&renderer);
    desc_ = desc;
    desc_.pixelSize = std::clamp(desc.pixelSize, 8.0f, 96.0f);
    rendererAlive_ = renderer.aliveToken();

    std::vector<RasterizedGlyph> glyphs;
    glyphs.reserve(kAsciiCount + 1u);

    bool rasterizedWin32 = false;
#if defined(_WIN32)
    const float rasterScale = static_cast<float>(std::clamp(desc_.rasterScale, 1u, 3u));
    const float rasterSize = desc_.pixelSize * rasterScale;
    std::wstring addedFontPath;
    if (!desc_.ttfPath.empty()) {
        addedFontPath = utf8ToWide(desc_.ttfPath);
        if (!addedFontPath.empty()) {
            AddFontResourceExW(addedFontPath.c_str(), FR_PRIVATE, nullptr);
        }
    }

    HDC hdc = CreateCompatibleDC(nullptr);
    if (hdc != nullptr) {
        std::wstring faceW = utf8ToWide(desc_.familyName);
        if (faceW.empty()) faceW = L"Segoe UI";

        HFONT hFont = CreateFontW(
            -static_cast<int>(std::round(rasterSize)),
            0, 0, 0,
            desc_.weight,
            desc_.italic ? TRUE : FALSE,
            FALSE, FALSE,
            DEFAULT_CHARSET,
            OUT_TT_PRECIS,
            CLIP_DEFAULT_PRECIS,
            ANTIALIASED_QUALITY,
            DEFAULT_PITCH | FF_DONTCARE,
            faceW.c_str());

        if (hFont != nullptr) {
            HGDIOBJ oldFont = SelectObject(hdc, hFont);
            TEXTMETRICW tm{};
            if (GetTextMetricsW(hdc, &tm)) {
                ascent_ = static_cast<float>(tm.tmAscent);
                descent_ = static_cast<float>(tm.tmDescent);
                lineHeight_ = static_cast<float>(tm.tmHeight + tm.tmExternalLeading);
            } else {
                ascent_ = rasterSize * 0.80f;
                descent_ = rasterSize * 0.22f;
                lineHeight_ = rasterSize * 1.24f;
            }

            MAT2 identity{};
            identity.eM11.value = 1;
            identity.eM22.value = 1;

            auto grabGlyph = [&](UINT cp, RasterizedGlyph& out) -> bool {
                out = {};
                out.codepoint = cp;
                GLYPHMETRICS gm{};
                const DWORD needed = GetGlyphOutlineW(hdc, cp, GGO_GRAY8_BITMAP, &gm, 0, nullptr, &identity);
                if (needed == GDI_ERROR) {
                    return false;
                }
                out.bearingX = static_cast<float>(gm.gmptGlyphOrigin.x);
                out.bearingY = static_cast<float>(gm.gmptGlyphOrigin.y);
                out.advanceX = static_cast<float>(gm.gmCellIncX);

                if (needed > 0u && gm.gmBlackBoxX > 0u && gm.gmBlackBoxY > 0u) {
                    std::vector<std::uint8_t> raw(needed, 0u);
                    if (GetGlyphOutlineW(hdc, cp, GGO_GRAY8_BITMAP, &gm, needed, raw.data(), &identity) != GDI_ERROR) {
                        out.w = gm.gmBlackBoxX;
                        out.h = gm.gmBlackBoxY;
                        out.alpha.resize(static_cast<std::size_t>(out.w) * out.h);
                        const std::uint32_t stride = (gm.gmBlackBoxX + 3u) & ~3u;
                        for (std::uint32_t row = 0; row < out.h; ++row) {
                            for (std::uint32_t col = 0; col < out.w; ++col) {
                                const std::uint32_t v = raw[static_cast<std::size_t>(row) * stride + col];
                                // GGO_GRAY8_BITMAP produces values 0..64
                                const std::uint32_t a = std::min(255u, (v * 255u + 32u) / 64u);
                                out.alpha[static_cast<std::size_t>(row) * out.w + col] =
                                    static_cast<std::uint8_t>(a);
                            }
                        }
                    }
                }
                return true;
            };

            bool allOk = true;
            for (std::uint32_t cp = kAsciiStart; cp <= kAsciiEnd; ++cp) {
                RasterizedGlyph g;
                if (!grabGlyph(cp, g)) {
                    allOk = false;
                    break;
                }
                glyphs.push_back(std::move(g));
            }
            if (allOk) {
                RasterizedGlyph ell;
                if (!grabGlyph(0x2026u, ell)) {
                    buildFallbackGlyph('.', rasterSize, ell);
                }
                glyphs.push_back(std::move(ell));
                rasterizedWin32 = true;
            }

            // Query hardware kerning pairs
            const DWORD kernCount = GetKerningPairsW(hdc, 0, nullptr);
            if (kernCount > 0u && kernCount < 16384u) {
                std::vector<KERNINGPAIR> pairs(kernCount);
                if (GetKerningPairsW(hdc, kernCount, pairs.data()) > 0u) {
                    for (const auto& kp : pairs) {
                        if (kp.iKernAmount != 0 &&
                            kp.wFirst >= kAsciiStart && kp.wFirst <= kAsciiEnd &&
                            kp.wSecond >= kAsciiStart && kp.wSecond <= kAsciiEnd) {
                            const std::uint64_t key =
                                (static_cast<std::uint64_t>(kp.wFirst) << 32u) |
                                static_cast<std::uint64_t>(kp.wSecond);
                            kerning_[key] = static_cast<float>(kp.iKernAmount);
                        }
                    }
                }
            }

            SelectObject(hdc, oldFont);
            DeleteObject(hFont);
        }
        DeleteDC(hdc);
    }

    if (!addedFontPath.empty()) {
        RemoveFontResourceExW(addedFontPath.c_str(), FR_PRIVATE, nullptr);
    }
#endif

    if (!rasterizedWin32) {
        glyphs.clear();
        ascent_ = desc_.pixelSize * 0.78f;
        descent_ = desc_.pixelSize * 0.22f;
        lineHeight_ = desc_.pixelSize * 1.25f;
        for (std::uint32_t cp = kAsciiStart; cp <= kAsciiEnd; ++cp) {
            RasterizedGlyph g;
            buildFallbackGlyph(cp, desc_.pixelSize, g);
            glyphs.push_back(std::move(g));
        }
        RasterizedGlyph ell;
        buildFallbackGlyph('.', desc_.pixelSize, ell);
        glyphs.push_back(std::move(ell));
    }

    // Normalize tabular numeral advances if requested (crucial for crisp HUD counters/FPS/timers)
    if (desc_.tabularNumbers && glyphs.size() >= kAsciiCount) {
        float maxDigitAdv = 0.0f;
        for (std::uint32_t d = '0'; d <= '9'; ++d) {
            maxDigitAdv = std::max(maxDigitAdv, glyphs[d - kAsciiStart].advanceX);
        }
        if (maxDigitAdv > 1.0f) {
            for (std::uint32_t d = '0'; d <= '9'; ++d) {
                auto& dg = glyphs[d - kAsciiStart];
                const float delta = maxDigitAdv - dg.advanceX;
                dg.bearingX += delta * 0.5f;
                dg.advanceX = maxDigitAdv;
            }
        }
    }

    const float metricScale = rasterizedWin32
        ? 1.0f / static_cast<float>(std::clamp(desc_.rasterScale, 1u, 3u)) : 1.0f;
    ascent_ *= metricScale;
    descent_ *= metricScale;
    lineHeight_ *= metricScale;
    for (auto& entry : kerning_) entry.second *= metricScale;

    // Shelf-pack glyphs into an RGBA8 atlas with 2px transparent gutters
    constexpr std::uint32_t kPad = 2u;
    std::uint32_t atlasW = 512u;
    auto tryPack = [&](std::uint32_t testW, std::uint32_t& outH,
                       std::vector<std::pair<std::uint32_t, std::uint32_t>>& coords) {
        coords.resize(glyphs.size());
        std::uint32_t penX = kPad;
        std::uint32_t penY = kPad;
        std::uint32_t rowH = 0u;
        for (std::size_t i = 0; i < glyphs.size(); ++i) {
            const auto& g = glyphs[i];
            if (g.w == 0u || g.h == 0u) {
                coords[i] = {0u, 0u};
                continue;
            }
            if (penX + g.w + kPad > testW) {
                penX = kPad;
                penY += rowH + kPad;
                rowH = 0u;
            }
            coords[i] = {penX, penY};
            penX += g.w + kPad;
            rowH = std::max(rowH, g.h);
        }
        outH = penY + rowH + kPad;
    };

    std::uint32_t neededH = 0u;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> coords;
    tryPack(atlasW, neededH, coords);
    if (neededH > 512u) {
        atlasW = 1024u;
        tryPack(atlasW, neededH, coords);
    }
    std::uint32_t atlasH = 64u;
    while (atlasH < neededH) {
        atlasH *= 2u;
    }

    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(atlasW) * atlasH * 4u, 0u);
    for (std::size_t i = 0; i < glyphs.size(); ++i) {
        const auto& g = glyphs[i];
        if (g.w == 0u || g.h == 0u) continue;
        const auto [px, py] = coords[i];
        for (std::uint32_t row = 0; row < g.h; ++row) {
            for (std::uint32_t col = 0; col < g.w; ++col) {
                const std::uint8_t a = g.alpha[static_cast<std::size_t>(row) * g.w + col];
                const std::size_t dst =
                    (static_cast<std::size_t>(py + row) * atlasW + (px + col)) * 4u;
                pixels[dst + 0u] = 255u;
                pixels[dst + 1u] = 255u;
                pixels[dst + 2u] = 255u;
                pixels[dst + 3u] = a;
            }
        }
    }

    auto texRes = renderer.createTextureFromRgba(atlasW, atlasH, pixels.data(), RHI::FilterMode::Linear, false);
    if (!texRes) {
        return Result<void>::err(texRes.error());
    }
    atlas_ = texRes.value();

    const float invW = 1.0f / static_cast<float>(atlasW);
    const float invH = 1.0f / static_cast<float>(atlasH);

    asciiGlyphs_.resize(kAsciiCount);
    for (std::size_t i = 0; i < glyphs.size(); ++i) {
        const auto& src = glyphs[i];
        const auto [px, py] = coords[i];
        UIGlyph ug;
        ug.width = static_cast<float>(src.w);
        ug.height = static_cast<float>(src.h);
        ug.bearingX = src.bearingX;
        ug.bearingY = src.bearingY;
        ug.advanceX = src.advanceX;
        ug.uv = {static_cast<float>(px) * invW,
                 static_cast<float>(py) * invH,
                 ug.width * invW,
                 ug.height * invH};
        ug.width *= metricScale;
        ug.height *= metricScale;
        ug.bearingX *= metricScale;
        ug.bearingY *= metricScale;
        ug.advanceX *= metricScale;
        ug.valid = true;
        if (i < kAsciiCount) {
            asciiGlyphs_[i] = ug;
        } else {
            ellipsisGlyph_ = ug;
        }
    }

    return Result<void>::ok();
}

const UIGlyph* UIFont::findGlyph(std::uint32_t codepoint) const noexcept {
    if (codepoint >= kAsciiStart && codepoint <= kAsciiEnd) {
        const std::size_t idx = static_cast<std::size_t>(codepoint - kAsciiStart);
        if (idx < asciiGlyphs_.size()) {
            return &asciiGlyphs_[idx];
        }
    }
    if (codepoint == 0x2026u && ellipsisGlyph_.valid) {
        return &ellipsisGlyph_;
    }
    if (!asciiGlyphs_.empty()) {
        return &asciiGlyphs_['?' - kAsciiStart];
    }
    return nullptr;
}

float UIFont::kerningOffset(std::uint32_t prevCp, std::uint32_t currCp) const noexcept {
    if (prevCp == 0u || kerning_.empty() || desc_.tabularNumbers) {
        return 0.0f;
    }
    const std::uint64_t key =
        (static_cast<std::uint64_t>(prevCp) << 32u) | static_cast<std::uint64_t>(currCp);
    const auto it = kerning_.find(key);
    return (it != kerning_.end()) ? it->second : 0.0f;
}

Vec2 UIFont::measure(std::string_view text, float scale, float letterSpacing) const noexcept {
    if (text.empty()) {
        return {0.0f, 0.0f};
    }
    if (!isValid() || asciiGlyphs_.empty()) {
        return Renderer2D::measureText(text, std::max(1.0f, (desc_.pixelSize * scale) / 8.0f));
    }

    const float sc = std::max(0.1f, scale);
    float penX = 0.0f;
    float maxW = 0.0f;
    int lines = 1;
    std::uint32_t prev = 0u;

    for (unsigned char rawCh : text) {
        if (rawCh == '\n') {
            maxW = std::max(maxW, std::max(0.0f, penX - letterSpacing));
            penX = 0.0f;
            prev = 0u;
            ++lines;
            continue;
        }
        const std::uint32_t cp = static_cast<std::uint32_t>(rawCh);
        if (const UIGlyph* g = findGlyph(cp)) {
            penX += kerningOffset(prev, cp) * sc;
            penX += g->advanceX * sc + letterSpacing;
        }
        prev = cp;
    }
    maxW = std::max(maxW, std::max(0.0f, penX - letterSpacing));
    const float totalH = (static_cast<float>(lines - 1) * lineHeight_ + (ascent_ + descent_)) * sc;
    return {maxW, totalH};
}

std::string UIFont::fitWithEllipsis(std::string_view text,
                                    float maxWidth,
                                    float scale,
                                    float letterSpacing) const {
    if (text.empty() || maxWidth <= 1.0f) {
        return {};
    }
    if (measure(text, scale, letterSpacing).x <= maxWidth) {
        return std::string(text);
    }
    const float ellW = measure("...", scale, letterSpacing).x;
    if (ellW >= maxWidth) {
        return "...";
    }
    std::string out;
    out.reserve(text.size() + 3u);
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\n') break;
        out.push_back(text[i]);
        if (measure(out, scale, letterSpacing).x + ellW > maxWidth) {
            out.pop_back();
            break;
        }
    }
    out += "...";
    return out;
}

void UIFont::draw(Renderer2D& renderer,
                  std::string_view text,
                  Vec2 topLeft,
                  Color color,
                  std::int16_t layer,
                  float scale,
                  float letterSpacing,
                  bool dropShadow) const {
    if (text.empty()) return;
    if (!isValid() || asciiGlyphs_.empty()) {
        const float pxScale = std::max(1.0f, (desc_.pixelSize * scale) / 8.0f);
        if (dropShadow) {
            renderer.drawText(text, topLeft + Vec2{1.0f, 1.5f}, pxScale,
                              Color::fromRgba8(0, 0, 0, static_cast<std::uint8_t>(color.a * 140.0f)),
                              layer);
        }
        renderer.drawText(text, topLeft, pxScale, color, static_cast<std::int16_t>(layer + (dropShadow ? 1 : 0)));
        return;
    }

    const float sc = std::max(0.1f, scale);
    float penX = std::round(topLeft.x);
    float baselineY = std::round(topLeft.y + ascent_ * sc);
    std::uint32_t prev = 0u;

    for (unsigned char rawCh : text) {
        if (rawCh == '\n') {
            penX = std::round(topLeft.x);
            baselineY += std::round(lineHeight_ * sc);
            prev = 0u;
            continue;
        }
        const std::uint32_t cp = static_cast<std::uint32_t>(rawCh);
        const UIGlyph* g = findGlyph(cp);
        if (g == nullptr) continue;

        penX += kerningOffset(prev, cp) * sc;
        if (g->width > 0.0f && g->height > 0.0f) {
            const float gx = std::round(penX + g->bearingX * sc);
            const float gy = std::round(baselineY - g->bearingY * sc);
            const Vec2 gsz{g->width * sc, g->height * sc};

            if (dropShadow) {
                SpriteDesc sd;
                sd.texture = atlas_;
                sd.position = {gx + 1.0f, gy + 1.5f};
                sd.size = gsz;
                sd.origin = {0.0f, 0.0f};
                sd.uv = g->uv;
                sd.color = Color::fromRgba8(0, 0, 0, static_cast<std::uint8_t>(std::clamp(color.a * 165.0f, 0.0f, 255.0f)));
                sd.layer = layer;
                renderer.drawSprite(sd);
            }

            SpriteDesc gd;
            gd.texture = atlas_;
            gd.position = {gx, gy};
            gd.size = gsz;
            gd.origin = {0.0f, 0.0f};
            gd.uv = g->uv;
            gd.color = color;
            gd.layer = static_cast<std::int16_t>(dropShadow ? (layer + 1) : layer);
            renderer.drawSprite(gd);
        }

        penX += g->advanceX * sc + letterSpacing;
        prev = cp;
    }
}

void UIFont::drawAligned(Renderer2D& renderer,
                         std::string_view text,
                         RectF bounds,
                         FontHAlign hAlign,
                         FontVAlign vAlign,
                         Color color,
                         std::int16_t layer,
                         float scale,
                         float letterSpacing,
                         bool dropShadow,
                         bool truncateEllipsis) const {
    if (text.empty()) return;
    std::string fittedStorage;
    std::string_view view = text;
    if (truncateEllipsis && bounds.width > 4.0f && text.find('\n') == std::string_view::npos) {
        fittedStorage = fitWithEllipsis(text, bounds.width, scale, letterSpacing);
        view = fittedStorage;
    }

    const Vec2 measured = measure(view, scale, letterSpacing);
    float x = bounds.x;
    if (hAlign == FontHAlign::Center) {
        x = bounds.x + (bounds.width - measured.x) * 0.5f;
    } else if (hAlign == FontHAlign::Right) {
        x = bounds.x + bounds.width - measured.x;
    }

    float y = bounds.y;
    if (vAlign == FontVAlign::Center) {
        y = bounds.y + (bounds.height - measured.y) * 0.5f;
    } else if (vAlign == FontVAlign::Bottom) {
        y = bounds.y + bounds.height - measured.y;
    }

    draw(renderer, view, {x, y}, color, layer, scale, letterSpacing, dropShadow);
}

Result<void> UIFontSet::initializeDefaults(Renderer2D& renderer) {
    shutdown(&renderer);
    boundAliveToken_ = renderer.aliveToken();
    boundRendererPtr_ = &renderer;

    UIFontDesc dDisplay;
    dDisplay.familyName = "Bahnschrift";
    dDisplay.pixelSize = 34.0f;
    dDisplay.rasterScale = 2;
    dDisplay.weight = 700;
    if (auto r = display.initialize(renderer, dDisplay); !r) return r;

    UIFontDesc dHeading;
    dHeading.familyName = "Bahnschrift";
    dHeading.pixelSize = 21.0f;
    dHeading.weight = 600;
    if (auto r = heading.initialize(renderer, dHeading); !r) return r;

    UIFontDesc dBody;
    dBody.familyName = "Segoe UI";
    dBody.pixelSize = 16.0f;
    dBody.weight = 600;
    if (auto r = body.initialize(renderer, dBody); !r) return r;

    UIFontDesc dCap;
    dCap.familyName = "Segoe UI";
    dCap.pixelSize = 13.0f;
    dCap.weight = 400;
    if (auto r = caption.initialize(renderer, dCap); !r) return r;

    UIFontDesc dMono;
    dMono.familyName = "Consolas";
    dMono.pixelSize = 14.0f;
    dMono.weight = 700;
    dMono.tabularNumbers = true;
    if (auto r = mono.initialize(renderer, dMono); !r) return r;

    return Result<void>::ok();
}

void UIFontSet::shutdown(Renderer2D* renderer) noexcept {
    display.shutdown(renderer);
    heading.shutdown(renderer);
    body.shutdown(renderer);
    caption.shutdown(renderer);
    mono.shutdown(renderer);
    boundAliveToken_.reset();
    boundRendererPtr_ = nullptr;
}

bool UIFontSet::isBoundTo(const Renderer2D& renderer) const noexcept {
    return isValid() && boundRendererPtr_ == &renderer && boundAliveToken_ && *boundAliveToken_;
}

} // namespace Matrix::UI
