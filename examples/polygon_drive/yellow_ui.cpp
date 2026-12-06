#include "yellow_ui.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace PolygonDrive {
namespace {

constexpr float kPi = 3.14159265358979323846f;

// Pure Shades of Yellow Palette (NO gradients, NO darks!)
inline Matrix::Color kYellowCream()  { return Matrix::Color::fromRgba8(255, 248, 184); }
inline Matrix::Color kYellowMain()   { return Matrix::Color::fromRgba8(238, 225, 106); } // #EEE16A
inline Matrix::Color kYellowHover()  { return Matrix::Color::fromRgba8(248, 238, 138); }
inline Matrix::Color kYellowWarm()   { return Matrix::Color::fromRgba8(224, 196, 54);  }
inline Matrix::Color kYellowBorder() { return Matrix::Color::fromRgba8(190, 152, 18);  }
inline Matrix::Color kYellowOchre()  { return Matrix::Color::fromRgba8(98, 70, 4);     }
inline Matrix::Color kYellowDeep()   { return Matrix::Color::fromRgba8(74, 52, 2);     }

// Splash Dark Grey (#26282D) + CREST Off-White (#F3F1ED)
inline Matrix::Color kSplashDarkGrey() { return Matrix::Color::fromRgba8(38, 40, 45); }
inline Matrix::Color kSplashOffWhite() { return Matrix::Color::fromRgba8(243, 241, 237); }

bool pointInRect(float x, float y, const Matrix::RectF& r) noexcept {
    return r.contains(x, y);
}

Matrix::Texture2D loadAssetPng(Matrix::Renderer2D& renderer, const std::string& relPath) {
    std::vector<std::string> prefixes{"", "polygon_drive/", "../", "examples/polygon_drive/"};
#ifdef _WIN32
    char exeBuf[MAX_PATH]{};
    const DWORD len = GetModuleFileNameA(nullptr, exeBuf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        std::string exePath(exeBuf, len);
        const std::size_t slash = exePath.find_last_of("\\/");
        if (slash != std::string::npos) {
            const std::string exeDir = exePath.substr(0, slash + 1);
            prefixes.insert(prefixes.begin(), exeDir + "polygon_drive/");
            prefixes.insert(prefixes.begin(), exeDir);
        }
    }
#endif
    for (const auto& p : prefixes) {
        auto res = renderer.loadTextureFromFile(p + relPath, Matrix::RHI::FilterMode::Linear);
        if (res.isOk() && res.value().isValid()) {
            return res.value();
        }
    }
    return {};
}

} // namespace

void YellowUI::initialize(Matrix::Renderer2D& renderer) {
    if (initialized_) return;
    (void)fonts_.initializeDefaults(renderer);
    texCrestLogo_ = loadAssetPng(renderer, "assets/crest_logo_white.png");
    texTitleWordmark_ = loadAssetPng(renderer, "assets/polygon_drive_title.png");
    initialized_ = true;
}

void YellowUI::shutdown(Matrix::Renderer2D& renderer) {
    if (!initialized_) return;
    fonts_.shutdown(&renderer);
    if (texCrestLogo_.isValid()) renderer.destroyTexture(texCrestLogo_);
    if (texTitleWordmark_.isValid()) renderer.destroyTexture(texTitleWordmark_);
    initialized_ = false;
}

void YellowUI::drawYellowCard(Matrix::Renderer2D& renderer,
                              Matrix::RectF rect,
                              float radius,
                              Matrix::Color fill,
                              Matrix::Color border,
                              float borderThickness) {
    Matrix::SdfBoxDesc box{};
    box.rect = rect;
    box.radii = Matrix::CornerRadii::all(radius);
    box.fillTop = fill;
    box.fillBottom = fill; // Zero gradient
    box.borderColor = border;
    box.borderThickness = borderThickness;
    box.shadowBlur = 0.0f;
    box.shadowColor = Matrix::Color::transparent();
    box.layer = 10;
    renderer.drawSdfBox(box);
}

bool YellowUI::drawYellowPillButton(Matrix::Renderer2D& renderer,
                                    Matrix::RectF rect,
                                    const std::string& label,
                                    bool selected,
                                    float mouseX,
                                    float mouseY,
                                    bool mouseDown,
                                    bool mouseJustPressed) {
    const bool hovered = pointInRect(mouseX, mouseY, rect);
    const bool pressed = hovered && mouseDown;
    const Matrix::Color fill = pressed ? kYellowWarm()
        : (hovered ? kYellowHover() : (selected ? kYellowCream() : kYellowMain()));
    const Matrix::Color border = (hovered || selected) ? kYellowDeep() : kYellowBorder();

    drawYellowCard(renderer, rect, rect.height * 0.5f, fill, border, (hovered || selected) ? 3.5f : 2.5f);

    // Subtle yellow rivet dots on pill ends matching POLYGON DRIVE 3D.svg button style!
    const float dotR = std::max(3.0f, rect.height * 0.08f);
    renderer.drawCircle({rect.x + rect.height * 0.34f, rect.y + rect.height * 0.5f}, dotR, kYellowWarm(), 14, 12);
    renderer.drawCircle({rect.x + rect.width - rect.height * 0.34f, rect.y + rect.height * 0.5f}, dotR, kYellowWarm(), 14, 12);

    fonts_.heading.drawAligned(renderer, label, rect, Matrix::UI::FontHAlign::Center,
                               Matrix::UI::FontVAlign::Center, kYellowDeep(), 14, 1.0f, 0.5f, false);
    return hovered && mouseJustPressed;
}

void YellowUI::renderSplash(Matrix::Renderer2D& renderer,
                            float width,
                            float height,
                            float progress,
                            const std::string& statusText) {
    // Dark grey background solely for CREST engine startup splash
    renderer.drawQuad({width * 0.5f, height * 0.5f}, {width, height}, kSplashDarkGrey(), 0.0f, 0);

    const float logoSize = std::min(width, height) * 0.28f;
    if (texCrestLogo_.isValid()) {
        Matrix::SpriteDesc sp{};
        sp.texture = texCrestLogo_;
        sp.position = {width * 0.5f, height * 0.44f};
        sp.size = {logoSize, logoSize};
        sp.color = Matrix::Color::white();
        sp.layer = 5;
        renderer.drawSprite(sp);
    } else {
        fonts_.display.drawAligned(renderer, "CREST ENGINE",
                                   {0.0f, height * 0.38f, width, 64.0f},
                                   Matrix::UI::FontHAlign::Center, Matrix::UI::FontVAlign::Center,
                                   kSplashOffWhite(), 5, 1.2f, 2.0f, false);
    }

    const float barW = std::min(420.0f, width * 0.46f);
    const float barH = 14.0f;
    const float barX = (width - barW) * 0.5f;
    const float barY = height * 0.68f;

    Matrix::SdfBoxDesc track{};
    track.rect = {barX, barY, barW, barH};
    track.radii = Matrix::CornerRadii::all(barH * 0.5f);
    track.fillTop = Matrix::Color::fromRgba8(62, 65, 72);
    track.fillBottom = track.fillTop;
    track.borderColor = Matrix::Color::fromRgba8(92, 96, 106);
    track.borderThickness = 1.5f;
    track.shadowBlur = 0.0f;
    track.shadowColor = Matrix::Color::transparent();
    track.layer = 6;
    renderer.drawSdfBox(track);

    const float fillW = std::max(barH, barW * std::clamp(progress, 0.0f, 1.0f));
    Matrix::SdfBoxDesc fill{};
    fill.rect = {barX, barY, fillW, barH};
    fill.radii = Matrix::CornerRadii::all(barH * 0.5f);
    fill.fillTop = kYellowMain();
    fill.fillBottom = kYellowMain();
    fill.shadowBlur = 0.0f;
    fill.shadowColor = Matrix::Color::transparent();
    fill.layer = 7;
    renderer.drawSdfBox(fill);

    fonts_.body.drawAligned(renderer, statusText,
                            {0.0f, barY + 24.0f, width, 28.0f},
                            Matrix::UI::FontHAlign::Center, Matrix::UI::FontVAlign::Center,
                            kSplashOffWhite(), 8, 1.0f, 0.8f, false);
}

void YellowUI::drawHud(Matrix::Renderer2D& renderer,
                       const UiSettings& settings,
                       const std::vector<BeamVehicleSpec>& catalog,
                       const VehicleTelemetry& telemetry,
                       const OpenWorld& world,
                       float width,
                       float height,
                       float fps) {
    const auto& spec = catalog[static_cast<std::size_t>(std::clamp(settings.selectedCarIdx, 0, static_cast<int>(catalog.size() - 1)))];

    // 1. Top-Left Rounded Yellow Card: District + Vehicle + FPS
    drawYellowCard(renderer, {20.0f, 18.0f, 310.0f, 68.0f}, 24.0f, kYellowMain(), kYellowBorder(), 2.5f);
    fonts_.heading.drawAligned(renderer, spec.displayName,
                               {38.0f, 22.0f, 274.0f, 30.0f},
                               Matrix::UI::FontHAlign::Left, Matrix::UI::FontVAlign::Center,
                               kYellowDeep(), 14, 0.92f, 0.3f, false);
    char subBuf[128]{};
    std::snprintf(subBuf, sizeof(subBuf), "%s  |  %.0f FPS", world.districtNameAt(telemetry.position).c_str(), fps);
    fonts_.caption.drawAligned(renderer, subBuf,
                               {38.0f, 52.0f, 274.0f, 24.0f},
                               Matrix::UI::FontHAlign::Left, Matrix::UI::FontVAlign::Center,
                               kYellowOchre(), 14, 1.0f, 0.2f, false);

    // 2. Top-Right Rounded Yellow Pill: Mode + Camera + Integrity
    const float trW = 360.0f;
    drawYellowCard(renderer, {width - trW - 20.0f, 18.0f, trW, 52.0f}, 26.0f, kYellowMain(), kYellowBorder(), 2.5f);
    const char* camNames[4] = {"CHASE", "CLOSE", "HOOD", "ORBIT"};
    char modeBuf[128]{};
    std::snprintf(modeBuf, sizeof(modeBuf), "%s [G]  |  %s [C]  |  HP %.0f%%",
                  telemetry.manualTransmission ? "MANUAL" : "AUTO",
                  camNames[std::clamp(settings.cameraMode, 0, 3)],
                  telemetry.structuralIntegrity * 100.0f);
    fonts_.body.drawAligned(renderer, modeBuf,
                            {width - trW - 8.0f, 18.0f, trW - 24.0f, 52.0f},
                            Matrix::UI::FontHAlign::Center, Matrix::UI::FontVAlign::Center,
                            kYellowDeep(), 14, 0.90f, 0.2f, false);

    // 3. Bottom-Left Rounded Yellow Minimap
    const float mapSize = 176.0f;
    const float mapX = 20.0f;
    const float mapY = height - mapSize - 20.0f;
    drawYellowCard(renderer, {mapX, mapY, mapSize, mapSize}, 26.0f, kYellowCream(), kYellowBorder(), 3.0f);

    const float mapCx = mapX + mapSize * 0.5f;
    const float mapCy = mapY + mapSize * 0.5f;
    const float mapScale = 0.22f; // 1m = 0.22px -> ~380m radius visible
    const float pad = 14.0f;

    auto mapPt = [&](float wx, float wz) -> Matrix::Vec2 {
        float sx = mapCx + (wx - telemetry.position.x) * mapScale;
        float sy = mapCy - (wz - telemetry.position.z) * mapScale;
        sx = std::clamp(sx, mapX + pad, mapX + mapSize - pad);
        sy = std::clamp(sy, mapY + pad, mapY + mapSize - pad);
        return {sx, sy};
    };

    for (const auto& seg : world.minimapRoads()) {
        const Matrix::Vec2 p0 = mapPt(seg.x0, seg.z0);
        const Matrix::Vec2 p1 = mapPt(seg.x1, seg.z1);
        renderer.drawLine(p0, p1, seg.isBridge ? 4.5f : 3.2f, seg.isBridge ? kYellowDeep() : kYellowBorder(), 12);
    }
    for (const auto& tc : world.traffic()) {
        const Matrix::Vec2 tp = mapPt(tc.pos.x, tc.pos.z);
        renderer.drawCircle(tp, 3.0f, kYellowOchre(), 10, 13);
    }
    // Player arrow
    renderer.drawCircle({mapCx, mapCy}, 6.0f, kYellowDeep(), 14, 15);
    renderer.drawCircle({mapCx, mapCy}, 3.0f, kYellowMain(), 12, 16);

    // 4. Bottom-Right Circular Yellow Tachometer & Speedometer
    const float gaugeR = 88.0f;
    const float gx = width - gaugeR - 24.0f;
    const float gy = height - gaugeR - 24.0f;
    drawYellowCard(renderer, {gx - gaugeR, gy - gaugeR, gaugeR * 2.0f, gaugeR * 2.0f},
                   gaugeR, kYellowMain(), kYellowBorder(), 3.5f);

    Matrix::SdfRingDesc trackRing{};
    trackRing.center = {gx, gy};
    trackRing.radius = gaugeR - 14.0f;
    trackRing.thickness = 10.0f;
    trackRing.startAngleRad = 2.35619f; // 135 deg
    trackRing.endAngleRad = 7.06858f;   // 405 deg
    trackRing.fillColor = kYellowWarm();
    trackRing.trackColor = kYellowWarm();
    trackRing.layer = 12;
    renderer.drawSdfRing(trackRing);

    const float rpmFrac = std::clamp(telemetry.rpmNormalized, 0.0f, 1.0f);
    Matrix::SdfRingDesc rpmRing = trackRing;
    rpmRing.endAngleRad = trackRing.startAngleRad + (trackRing.endAngleRad - trackRing.startAngleRad) * rpmFrac;
    rpmRing.fillColor = kYellowDeep();
    rpmRing.trackColor = Matrix::Color::transparent();
    rpmRing.layer = 13;
    renderer.drawSdfRing(rpmRing);

    char spdBuf[32]{};
    std::snprintf(spdBuf, sizeof(spdBuf), "%.0f", telemetry.speedKmh);
    fonts_.display.drawAligned(renderer, spdBuf,
                               {gx - 64.0f, gy - 34.0f, 128.0f, 44.0f},
                               Matrix::UI::FontHAlign::Center, Matrix::UI::FontVAlign::Center,
                               kYellowDeep(), 15, 1.05f, 0.0f, false);
    fonts_.caption.drawAligned(renderer, "KM/H",
                               {gx - 40.0f, gy + 8.0f, 80.0f, 20.0f},
                               Matrix::UI::FontHAlign::Center, Matrix::UI::FontVAlign::Center,
                               kYellowOchre(), 15, 0.95f, 0.5f, false);

    // Gear badge inside bottom of tach
    char gearBuf[16]{};
    if (telemetry.gear < 0) std::snprintf(gearBuf, sizeof(gearBuf), "R");
    else if (telemetry.gear == 0) std::snprintf(gearBuf, sizeof(gearBuf), "N");
    else std::snprintf(gearBuf, sizeof(gearBuf), "G%d", telemetry.gear);
    drawYellowCard(renderer, {gx - 28.0f, gy + 30.0f, 56.0f, 28.0f}, 14.0f, kYellowCream(), kYellowDeep(), 2.0f);
    fonts_.body.drawAligned(renderer, gearBuf,
                            {gx - 28.0f, gy + 30.0f, 56.0f, 28.0f},
                            Matrix::UI::FontHAlign::Center, Matrix::UI::FontVAlign::Center,
                            kYellowDeep(), 15, 1.0f, 0.0f, false);

    // Nitro Pill Bar left of tachometer
    const float nW = 110.0f;
    const float nH = 26.0f;
    const float nX = gx - gaugeR - nW - 14.0f;
    const float nY = height - nH - 24.0f;
    drawYellowCard(renderer, {nX, nY, nW, nH}, 13.0f, kYellowCream(), kYellowBorder(), 2.0f);
    const float nfW = std::max(16.0f, (nW - 8.0f) * std::clamp(telemetry.nitroAmount, 0.0f, 1.0f));
    drawYellowCard(renderer, {nX + 4.0f, nY + 4.0f, nfW, nH - 8.0f}, 9.0f, kYellowWarm(), Matrix::Color::transparent(), 0.0f);
    fonts_.caption.drawAligned(renderer, "NITRO",
                               {nX, nY, nW, nH},
                               Matrix::UI::FontHAlign::Center, Matrix::UI::FontVAlign::Center,
                               kYellowDeep(), 15, 0.90f, 0.4f, false);

    // 5. Center-Bottom Compact Controls Pill
    if (settings.showControlsBar) {
        const float barW = std::min(620.0f, width - 460.0f);
        if (barW > 260.0f) {
            const float bx = (width - barW) * 0.5f;
            const float by = height - 48.0f;
            drawYellowCard(renderer, {bx, by, barW, 30.0f}, 15.0f, kYellowMain(), kYellowBorder(), 2.0f);
            fonts_.caption.drawAligned(renderer, "WASD DRIVE  |  SPACE DRIFT  |  SHIFT NITRO  |  R RESET  |  T REPAIR  |  ESC MENU",
                                       {bx + 10.0f, by, barW - 20.0f, 30.0f},
                                       Matrix::UI::FontHAlign::Center, Matrix::UI::FontVAlign::Center,
                                       kYellowDeep(), 15, 0.92f, 0.2f, false);
        }
    }
}

UiAction YellowUI::updateAndRender(Matrix::Renderer2D& renderer,
                                   GameScreen& screen,
                                   UiSettings& settings,
                                   const std::vector<BeamVehicleSpec>& catalog,
                                   const VehicleTelemetry& telemetry,
                                   const OpenWorld& world,
                                   float width,
                                   float height,
                                   float mouseX,
                                   float mouseY,
                                   bool mouseDown,
                                   bool mouseJustPressed,
                                   float fps) {
    UiAction action{};

    if (screen == GameScreen::Playing) {
        drawHud(renderer, settings, catalog, telemetry, world, width, height, fps);
        return action;
    }

    if (screen == GameScreen::TitleMenu) {
        // Exact POLYGON DRIVE 3D.svg Title Layout!
        if (texTitleWordmark_.isValid()) {
            const float titleW = std::min(width * 0.74f, 1060.0f);
            const float titleH = titleW * (145.0f / 1092.0f);
            Matrix::SpriteDesc sp{};
            sp.texture = texTitleWordmark_;
            sp.position = {width * 0.5f, height * 0.18f};
            sp.size = {titleW, titleH};
            sp.color = Matrix::Color::white();
            sp.layer = 12;
            renderer.drawSprite(sp);
        }

        const float btnW = 260.0f;
        const float btnH = 68.0f;
        const float btnX = (width - btnW) * 0.5f;
        const float startY = height * 0.41f;
        const float gap = 16.0f;

        if (drawYellowPillButton(renderer, {btnX, startY, btnW, btnH}, "DRIVE", false, mouseX, mouseY, mouseDown, mouseJustPressed)) {
            screen = GameScreen::Playing;
            action.startDrive = true;
        }
        if (drawYellowPillButton(renderer, {btnX, startY + (btnH + gap), btnW, btnH}, "GARAGE", false, mouseX, mouseY, mouseDown, mouseJustPressed)) {
            screen = GameScreen::Garage;
        }
        if (drawYellowPillButton(renderer, {btnX, startY + (btnH + gap) * 2.0f, btnW, btnH}, "OPTIONS", false, mouseX, mouseY, mouseDown, mouseJustPressed)) {
            screen = GameScreen::Options;
        }
        if (drawYellowPillButton(renderer, {btnX, startY + (btnH + gap) * 3.0f, btnW, btnH}, "QUIT", false, mouseX, mouseY, mouseDown, mouseJustPressed)) {
            action.quitGame = true;
        }
        return action;
    }

    // Centered Yellow Rounded Modal for Garage / Options / Paused
    const float modalW = std::min(620.0f, width * 0.84f);
    const float modalH = std::min(500.0f, height * 0.82f);
    const float mx = (width - modalW) * 0.5f;
    const float my = (height - modalH) * 0.5f;
    drawYellowCard(renderer, {mx, my, modalW, modalH}, 32.0f, kYellowCream(), kYellowDeep(), 4.0f);

    if (screen == GameScreen::Garage) {
        fonts_.display.drawAligned(renderer, "GARAGE", {mx, my + 20.0f, modalW, 44.0f},
                                   Matrix::UI::FontHAlign::Center, Matrix::UI::FontVAlign::Center,
                                   kYellowDeep(), 14, 0.9f, 0.5f, false);

        for (std::size_t i = 0; i < catalog.size(); ++i) {
            const float by = my + 82.0f + static_cast<float>(i) * 62.0f;
            const bool sel = (settings.selectedCarIdx == static_cast<int>(i));
            const std::string label = catalog[i].displayName + "  (" + catalog[i].classTag + ")";
            if (drawYellowPillButton(renderer, {mx + 42.0f, by, modalW - 84.0f, 50.0f}, label, sel,
                                     mouseX, mouseY, mouseDown, mouseJustPressed)) {
                settings.selectedCarIdx = static_cast<int>(i);
                action.carChanged = true;
            }
        }
        if (drawYellowPillButton(renderer, {mx + modalW * 0.5f - 110.0f, my + modalH - 72.0f, 220.0f, 52.0f},
                                 "DRIVE NOW", false, mouseX, mouseY, mouseDown, mouseJustPressed)) {
            screen = GameScreen::Playing;
            action.startDrive = true;
        }
    } else if (screen == GameScreen::Options) {
        fonts_.display.drawAligned(renderer, "OPTIONS", {mx, my + 20.0f, modalW, 44.0f},
                                   Matrix::UI::FontHAlign::Center, Matrix::UI::FontVAlign::Center,
                                   kYellowDeep(), 14, 0.9f, 0.5f, false);

        if (drawYellowPillButton(renderer, {mx + 60.0f, my + 100.0f, modalW - 120.0f, 56.0f},
                                 settings.manualTransmission ? "TRANSMISSION: MANUAL [Q/E]" : "TRANSMISSION: AUTOMATIC",
                                 false, mouseX, mouseY, mouseDown, mouseJustPressed)) {
            settings.manualTransmission = !settings.manualTransmission;
        }

        char volLabel[64]{};
        std::snprintf(volLabel, sizeof(volLabel), "ENGINE VOLUME: %.0f%%", settings.masterVolume * 100.0f);
        if (drawYellowPillButton(renderer, {mx + 60.0f, my + 174.0f, modalW - 120.0f, 56.0f},
                                 volLabel, false, mouseX, mouseY, mouseDown, mouseJustPressed)) {
            settings.masterVolume += 0.20f;
            if (settings.masterVolume > 1.05f) settings.masterVolume = 0.20f;
        }

        if (drawYellowPillButton(renderer, {mx + 60.0f, my + 248.0f, modalW - 120.0f, 56.0f},
                                 settings.showControlsBar ? "CONTROLS BAR: ON" : "CONTROLS BAR: OFF",
                                 false, mouseX, mouseY, mouseDown, mouseJustPressed)) {
            settings.showControlsBar = !settings.showControlsBar;
        }

        if (drawYellowPillButton(renderer, {mx + modalW * 0.5f - 100.0f, my + modalH - 74.0f, 200.0f, 52.0f},
                                 "BACK", false, mouseX, mouseY, mouseDown, mouseJustPressed)) {
            screen = GameScreen::TitleMenu;
        }
    } else if (screen == GameScreen::Paused) {
        fonts_.display.drawAligned(renderer, "PAUSED", {mx, my + 22.0f, modalW, 44.0f},
                                   Matrix::UI::FontHAlign::Center, Matrix::UI::FontVAlign::Center,
                                   kYellowDeep(), 14, 0.9f, 0.5f, false);

        if (drawYellowPillButton(renderer, {mx + 90.0f, my + 96.0f, modalW - 180.0f, 54.0f},
                                 "RESUME", false, mouseX, mouseY, mouseDown, mouseJustPressed)) {
            screen = GameScreen::Playing;
        }
        if (drawYellowPillButton(renderer, {mx + 90.0f, my + 164.0f, modalW - 180.0f, 54.0f},
                                 "REPAIR & RESET CAR", false, mouseX, mouseY, mouseDown, mouseJustPressed)) {
            action.repairCar = true;
            action.resetCar = true;
            screen = GameScreen::Playing;
        }
        if (drawYellowPillButton(renderer, {mx + 90.0f, my + 232.0f, modalW - 180.0f, 54.0f},
                                 "GARAGE", false, mouseX, mouseY, mouseDown, mouseJustPressed)) {
            screen = GameScreen::Garage;
        }
        if (drawYellowPillButton(renderer, {mx + 90.0f, my + 300.0f, modalW - 180.0f, 54.0f},
                                 "MAIN MENU", false, mouseX, mouseY, mouseDown, mouseJustPressed)) {
            screen = GameScreen::TitleMenu;
        }
        if (drawYellowPillButton(renderer, {mx + 90.0f, my + 368.0f, modalW - 180.0f, 54.0f},
                                 "QUIT", false, mouseX, mouseY, mouseDown, mouseJustPressed)) {
            action.quitGame = true;
        }
    }

    return action;
}

} // namespace PolygonDrive
