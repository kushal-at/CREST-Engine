#include "matrix/core/engine.hpp"
#include "matrix/core/logger.hpp"
#include "matrix/renderer/rhi_device.hpp"
#include "matrix/renderer2d/renderer2d.hpp"
#include "matrix/ui/ui.hpp"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace {

void writePpm(const char* path, std::uint32_t w, std::uint32_t h, const std::vector<std::uint8_t>& rgba) {
    std::ofstream out(path, std::ios::binary);
    if (!out) return;
    out << "P6\n" << w << " " << h << "\n255\n";
    std::vector<std::uint8_t> rgb(static_cast<std::size_t>(w) * h * 3u);
    for (std::size_t i = 0, n = static_cast<std::size_t>(w) * h; i < n; ++i) {
        rgb[i * 3u + 0u] = rgba[i * 4u + 0u];
        rgb[i * 3u + 1u] = rgba[i * 4u + 1u];
        rgb[i * 3u + 2u] = rgba[i * 4u + 2u];
    }
    out.write(reinterpret_cast<const char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
}

class UIShowcaseApp final : public Matrix::IApplication {
public:
    explicit UIShowcaseApp(bool offscreenTest) : offscreenTest_(offscreenTest) {}

    Matrix::Result<void> onInitialize(Matrix::Engine& engine) override {
        Matrix::RHI::DeviceDesc d;
        if (offscreenTest_) {
            d.backend = Matrix::RHI::BackendKind::Direct3D12;
            d.width = 1280;
            d.height = 720;
        } else {
            d.backend = engine.config().headless ? Matrix::RHI::BackendKind::Null : Matrix::RHI::BackendKind::Auto;
            d.nativeWindowHandle = engine.window() ? engine.window()->nativeHandle() : nullptr;
            if (engine.window() != nullptr) {
                d.width = engine.window()->width();
                d.height = engine.window()->height();
            }
        }
        auto rhiRes = Matrix::RHI::createRHIDevice(d);
        if (!rhiRes) {
            d.backend = Matrix::RHI::BackendKind::Null;
            rhiRes = Matrix::RHI::createRHIDevice(d);
            if (!rhiRes) return Matrix::Result<void>::err(rhiRes.error());
        }
        rhi_ = std::move(rhiRes).value();

        renderer_ = std::make_unique<Matrix::Renderer2D>(*rhi_);
        auto r = renderer_->initialize();
        if (!r) return r;

        ui_.ensureFonts(*renderer_);
        ui_.ensureAssets(*renderer_);
        ui_.setStylePreset(Matrix::UI::UIStylePreset::ObsidianTactical);
        ui_.pushToast("Citadel operations / systems online", Matrix::UI::ToastKind::Success, 6.0f);

        camera_.setViewport(rhi_->swapchainWidth(), rhi_->swapchainHeight());
        camera_.position = {static_cast<float>(rhi_->swapchainWidth()) * 0.5f,
                            static_cast<float>(rhi_->swapchainHeight()) * 0.5f};
        return Matrix::Result<void>::ok();
    }

    void onUpdate(Matrix::Engine& engine, double dt) override {
        dt_ = static_cast<float>(dt);
        if (engine.input().isKeyPressed(Matrix::KeyCode::Escape) && !modalOpen_) {
            engine.requestShutdown();
        }
    }

    void onRender(Matrix::Engine& engine, double) override {
        const std::uint32_t vpW = rhi_->swapchainWidth();
        const std::uint32_t vpH = rhi_->swapchainHeight();
        camera_.setViewport(vpW, vpH);
        camera_.position = {static_cast<float>(vpW) * 0.5f, static_cast<float>(vpH) * 0.5f};

        const float w = static_cast<float>(vpW);
        const float h = static_cast<float>(vpH);

        renderer_->beginScene(camera_, Matrix::SortMode::LayerAndTexture);
        ui_.beginFrame(engine.input(), vpW, vpH, Matrix::UI::CoordinateSpace::ScreenTopLeft, dt_);

        const auto& th = ui_.theme;
        const auto& assets = ui_.assets();

        renderer_->drawQuad({w * 0.5f, h * 0.5f}, {w, h}, Matrix::Color::fromRgba8(18, 28, 33), 0.0f, 0);
        assets.drawCitadel(*renderer_, {440, 95, 490, 440}, 3.0f, 0);

        // Smooth directional gradient reading scrims (fade cleanly to transparent — NO outer box lines!)
        ui_.fadeScrim(*renderer_, {0.0f, 0.0f, 540.0f, h},
                      Matrix::Color::fromRgba8(7, 10, 16, 220),
                      Matrix::Color::fromRgba8(7, 10, 16, 0), true, 4);
        ui_.fadeScrim(*renderer_, {0.0f, 0.0f, w, 92.0f},
                      Matrix::Color::fromRgba8(7, 10, 16, 210),
                      Matrix::Color::fromRgba8(7, 10, 16, 0), false, 4);
        ui_.fadeScrim(*renderer_, {0.0f, h - 135.0f, w, 135.0f},
                      Matrix::Color::fromRgba8(7, 10, 16, 0),
                      Matrix::Color::fromRgba8(7, 10, 16, 215), false, 4);

        // 2. Open Architectural Top Bar (Borderless AAA Pause / Game Navigation)
        ui_.drawFontText(*renderer_, Matrix::UI::FontRole::Display, "HEKROSS",
                         {42.0f, 16.0f, 210.0f, 44.0f}, th.textColor,
                         Matrix::UI::HAlign::Left, Matrix::UI::VAlign::Center, 0.92f, 16, true);
        ui_.drawFontText(*renderer_, Matrix::UI::FontRole::Caption, "CITADEL OPERATIONS // UI LAB",
                         {44.0f, 54.0f, 260.0f, 20.0f}, th.accent,
                         Matrix::UI::HAlign::Left, Matrix::UI::VAlign::Center, 1.0f, 16, true);

        static const std::vector<std::string_view> kTabs = {"LOADOUT", "MAP", "SETTINGS", "CAREER"};
        (void)ui_.tabBar(*renderer_, Matrix::UI::ImmediateUI::hashId("nav_tabs"),
                         {340.0f, 20.0f, 450.0f, 44.0f}, kTabs, activeTab_, 16);

        // Top-right Palworld/GTA Open Player Level & Currency Cluster (floating, non-boxed!)
        ui_.drawIcon(*renderer_, Matrix::UI::UIIcon::Trophy,
                     {w - 275.0f, 38.0f}, 24.0f, th.accentSecondary, 16, true);
        ui_.drawFontText(*renderer_, Matrix::UI::FontRole::Mono, "LVL 42",
                         {w - 255.0f, 22.0f, 82.0f, 22.0f}, th.textColor,
                         Matrix::UI::HAlign::Left, Matrix::UI::VAlign::Center, 1.05f, 16, true);
        ui_.drawFontText(*renderer_, Matrix::UI::FontRole::Caption, "DIAMOND II",
                         {w - 255.0f, 43.0f, 100.0f, 16.0f}, th.accentSecondary,
                         Matrix::UI::HAlign::Left, Matrix::UI::VAlign::Center, 0.95f, 16, true);

        ui_.drawIcon(*renderer_, Matrix::UI::UIIcon::Compass, {w - 135.0f, 38.0f}, 22.0f, th.successColor, 16, true);
        ui_.drawFontText(*renderer_, Matrix::UI::FontRole::Mono, "14 MS",
                         {w - 116.0f, 22.0f, 84.0f, 22.0f}, th.textColor,
                         Matrix::UI::HAlign::Left, Matrix::UI::VAlign::Center, 1.0f, 16, true);
        ui_.drawFontText(*renderer_, Matrix::UI::FontRole::Caption, "TOKYO-01",
                         {w - 116.0f, 43.0f, 92.0f, 16.0f}, th.mutedTextColor,
                         Matrix::UI::HAlign::Left, Matrix::UI::VAlign::Center, 0.92f, 16, true);

        // 3. Left Column: Authentic GTA V Borderless Interaction / Pause Menu (ZERO enclosing boxes!)
        ui_.pushVStack({42.0f, 114.0f, 385.0f, 410.0f}, 6.0f);

        if (ui_.menuItem(*renderer_, Matrix::UI::ImmediateUI::hashId("m_resume"),
                         ui_.nextSlot(44.0f), "DEPLOY TO CITADEL", "READY",
                         Matrix::UI::UIIcon::Play, activeMenuIdx_ == 0, 22)) {
            activeMenuIdx_ = 0;
            ui_.pushToast("Deploying into Ascent Courtyard", Matrix::UI::ToastKind::Success, 2.5f);
        }

        static const std::vector<std::string_view> kQuals = {"LOW", "MEDIUM", "HIGH", "ULTRA"};
        if (ui_.menuCycle(*renderer_, Matrix::UI::ImmediateUI::hashId("m_qual"),
                          ui_.nextSlot(40.0f), "Graphics Preset", kQuals, qualityIndex_,
                          Matrix::UI::UIIcon::Layers, 22)) {
            activeMenuIdx_ = 1;
        }

        static const std::vector<std::string_view> kThemes = {"OBSIDIAN", "SLATE", "BRASS", "LIGHT"};
        if (ui_.menuCycle(*renderer_, Matrix::UI::ImmediateUI::hashId("m_theme"),
                          ui_.nextSlot(40.0f), "HUD Theme Skin", kThemes, themeIndex_,
                          Matrix::UI::UIIcon::Settings, 22)) {
            activeMenuIdx_ = 2;
            ui_.setStylePreset(static_cast<Matrix::UI::UIStylePreset>(themeIndex_));
        }

        if (ui_.menuItem(*renderer_, Matrix::UI::ImmediateUI::hashId("m_callsign"),
                         ui_.nextSlot(40.0f), "Operator Callsign", callsign_,
                         Matrix::UI::UIIcon::User, false, 22)) {
            activeMenuIdx_ = 3;
        }

        // Open borderless toggles & sliders cleanly floating over gradient scrim
        (void)ui_.toggle(*renderer_, Matrix::UI::ImmediateUI::hashId("m_hdr"),
                         ui_.nextSlot(38.0f), "HDR Bloom & Reflections", hdrEnabled_, 1.0f, std::nullopt, 22);
        (void)ui_.toggle(*renderer_, Matrix::UI::ImmediateUI::hashId("m_audio"),
                         ui_.nextSlot(38.0f), "3D Spatial Sound Engine", spatialAudio_, 1.0f, std::nullopt, 22);

        char fovBuf[24];
        std::snprintf(fovBuf, sizeof(fovBuf), "%.0f deg", fov_);
        (void)ui_.slider(*renderer_, Matrix::UI::ImmediateUI::hashId("m_fov"),
                         ui_.nextSlot(44.0f), "Field of View", fov_, 70.0f, 120.0f, fovBuf, 1.0f, std::nullopt, 22);

        if (ui_.menuItem(*renderer_, Matrix::UI::ImmediateUI::hashId("m_modal"),
                         ui_.nextSlot(40.0f), "Match Rules & Options", "CUSTOM",
                         Matrix::UI::UIIcon::Shield, false, 22)) {
            modalOpen_ = true;
        }
        ui_.popLayout();

        // 4. Center-Right Hero: GTA V / Palworld 8-Sector Radial Weapon & Tactical Wheel
        static const std::vector<Matrix::UI::RadialWheelItem> kWheelItems = {
            {"VANDAL", "ASSAULT RIFLE", Matrix::UI::UIIcon::Rifle,     Matrix::Color::fromRgba8(255, 70, 85)},
            {"FROST NOVA",   "CRYOGENIC ULT", Matrix::UI::UIIcon::Bolt,      Matrix::Color::fromRgba8(64, 212, 255)},
            {"AEGIS SHIELD", "ACTIVE BARRIER",Matrix::UI::UIIcon::Shield,    Matrix::Color::fromRgba8(52, 211, 153)},
            {"RECON PULSE",  "SONAR DART",    Matrix::UI::UIIcon::Crosshair, Matrix::Color::fromRgba8(245, 180, 65)},
            {"COMBAT BLADE", "MELEE SLASH",   Matrix::UI::UIIcon::Sword,     Matrix::Color::fromRgba8(180, 140, 255)},
            {"MED-STIM",     "+50 HEALTH",    Matrix::UI::UIIcon::Heart,     Matrix::Color::fromRgba8(74, 222, 128)},
            {"WAYPOINT",     "PING SECTOR",   Matrix::UI::UIIcon::Compass,   Matrix::Color::fromRgba8(56, 189, 248)},
            {"OVERDRIVE",    "WEAPON BOOST",  Matrix::UI::UIIcon::Star,      Matrix::Color::fromRgba8(251, 146, 60)},
        };
        if (ui_.radialWheel(*renderer_, Matrix::UI::ImmediateUI::hashId("weapon_wheel"),
                            {1050.0f, 340.0f}, 88.0f, 142.0f, kWheelItems, wheelIdx_, 32)) {
            ui_.pushToast("Equipped " + std::string(kWheelItems[static_cast<std::size_t>(wheelIdx_)].label),
                          Matrix::UI::ToastKind::Info, 2.5f);
        }

        // 5. Bottom-Left Open Palworld/Tactical Player Vitality Cluster (ZERO enclosed boxes!)
        ui_.drawIcon(*renderer_, Matrix::UI::UIIcon::Heart, {56.0f, h - 88.0f}, 24.0f, th.successColor, 22, true);
        ui_.drawFontText(*renderer_, Matrix::UI::FontRole::Display, "100",
                         {76.0f, h - 104.0f, 80.0f, 34.0f}, th.textColor,
                         Matrix::UI::HAlign::Left, Matrix::UI::VAlign::Center, 0.85f, 22, true);
        ui_.statBar(*renderer_, {158.0f, h - 94.0f, 230.0f, 14.0f}, 0.86f, 0.96f, th.successColor, 5u, -0.18f, 22);

        ui_.drawIcon(*renderer_, Matrix::UI::UIIcon::Shield, {56.0f, h - 54.0f}, 22.0f, th.accentSecondary, 22, true);
        ui_.drawFontText(*renderer_, Matrix::UI::FontRole::Mono, "50",
                         {78.0f, h - 66.0f, 60.0f, 24.0f}, th.accentSecondary,
                         Matrix::UI::HAlign::Left, Matrix::UI::VAlign::Center, 1.15f, 22, true);
        ui_.statBar(*renderer_, {158.0f, h - 60.0f, 185.0f, 10.0f}, 0.65f, 0.65f, th.accentSecondary, 4u, -0.18f, 22);

        // 6. Bottom-Right Sculpted 9-Slice Ability & Weapon Dock (Palworld-style textured slots + 3D keycaps)
        const float slotY = h - 122.0f;
        const float slotS = 68.0f;
        const float dockX = w - 348.0f;
        (void)ui_.abilitySlot(*renderer_, Matrix::UI::ImmediateUI::hashId("ab_e"),
                              {dockX + 0.0f, slotY, slotS, slotS}, "E",
                              Matrix::UI::UIIcon::Shield, 0.0f, 2, false, true, std::nullopt, 22);
        (void)ui_.abilitySlot(*renderer_, Matrix::UI::ImmediateUI::hashId("ab_q"),
                              {dockX + 82.0f, slotY, slotS, slotS}, "Q",
                              Matrix::UI::UIIcon::Crosshair, 0.35f, 1, false, true, th.accentSecondary, 22);
        (void)ui_.abilitySlot(*renderer_, Matrix::UI::ImmediateUI::hashId("ab_c"),
                              {dockX + 164.0f, slotY, slotS, slotS}, "C",
                              Matrix::UI::UIIcon::Bolt, 0.0f, 0, true, false,
                              Matrix::Color::fromRgba8(64, 212, 255), 22);
        (void)ui_.abilitySlot(*renderer_, Matrix::UI::ImmediateUI::hashId("ab_x"),
                              {dockX + 246.0f, slotY, slotS, slotS}, "X",
                              Matrix::UI::UIIcon::Rifle, 0.0f, -1, false, false, std::nullopt, 22);

        // Keycap Hint Footer (bottom center-left)
        ui_.keycap(*renderer_, {42.0f, h - 30.0f}, "ESC", "Back", 22);
        ui_.keycap(*renderer_, {145.0f, h - 30.0f}, "TAB", "Wheel Select", 22);
        ui_.keycap(*renderer_, {295.0f, h - 30.0f}, "ENTER", "Confirm", 22);

        if (ui_.beginModal(*renderer_, Matrix::UI::ImmediateUI::hashId("rules_modal"),
                           "CUSTOM MATCH RULES", 420.0f, 190.0f, modalOpen_, 80)) {
            ui_.drawFontText(*renderer_, Matrix::UI::FontRole::Body,
                             "Enable Tournament Mode with 128-tick simulation?",
                             ui_.nextSlot(50.0f), th.mutedTextColor,
                             Matrix::UI::HAlign::Left, Matrix::UI::VAlign::Center, 0.95f, 84);
            const auto mr = ui_.nextSlot(42.0f);
            ui_.pushHStack(mr, 12.0f);
            if (ui_.buttonEx(*renderer_, Matrix::UI::ImmediateUI::hashId("m_ok"), ui_.nextSlot(180.0f),
                             "CONFIRM", Matrix::UI::ButtonVariant::Primary, Matrix::UI::UIIcon::Check, false, std::nullopt, 84)) {
                modalOpen_ = false;
                ui_.pushToast("Tournament rules locked", Matrix::UI::ToastKind::Success, 2.5f);
            }
            if (ui_.buttonEx(*renderer_, Matrix::UI::ImmediateUI::hashId("m_cancel"), ui_.nextSlot(140.0f),
                             "CANCEL", Matrix::UI::ButtonVariant::Ghost, Matrix::UI::UIIcon::Close, false, std::nullopt, 84)) {
                modalOpen_ = false;
            }
            ui_.popLayout();
            ui_.endModal(*renderer_);
        }

        ui_.endFrame(*renderer_);
        const auto endRes = renderer_->endScene();

        if (offscreenTest_) {
            ++offscreenFrames_;
            if (offscreenFrames_ == 12u && endRes.isOk()) {
                std::vector<std::uint8_t> rgba;
                std::uint32_t rw = 0, rh = 0;
                const auto rb = rhi_->readbackBackbuffer(rgba, rw, rh);
                bool varied = false;
                if (rb && rgba.size() >= 8) {
                    for (std::size_t i = 4; i < rgba.size(); i += 4) {
                        if (rgba[i] != rgba[0] || rgba[i + 1] != rgba[1] || rgba[i + 2] != rgba[2]) {
                            varied = true;
                            break;
                        }
                    }
                }
                if (rb && varied) {
                    writePpm("ui_showcase_diag.ppm", rw, rh, rgba);
                }
                readbackOk_ = rb.isOk() && varied;
                MATRIX_LOG_INFO("UIShowcase",
                                "offscreen frames=" + std::to_string(offscreenFrames_) +
                                " readback=" + (readbackOk_ ? "OK" : "FAIL") +
                                " draws=" + std::to_string(renderer_->stats().drawCalls) +
                                " items=" + std::to_string(renderer_->stats().spritesSubmitted));
                engine.requestShutdown();
            }
        }
    }

    void onShutdown(Matrix::Engine&) noexcept override {
        if (renderer_) renderer_->shutdown();
    }

    [[nodiscard]] bool readbackOk() const noexcept { return readbackOk_; }

private:
    bool offscreenTest_ = false;
    bool readbackOk_ = false;
    std::uint32_t offscreenFrames_ = 0;
    float dt_ = 1.0f / 60.0f;

    std::unique_ptr<Matrix::RHI::IRHIDevice> rhi_;
    std::unique_ptr<Matrix::Renderer2D> renderer_;
    Matrix::Camera2D camera_{};
    Matrix::UI::ImmediateUI ui_{};

    int activeTab_ = 0;
    int activeMenuIdx_ = 0;
    int themeIndex_ = 0;
    int qualityIndex_ = 2;
    int wheelIdx_ = 0;
    bool hdrEnabled_ = true;
    bool spatialAudio_ = true;
    bool modalOpen_ = false;
    float fov_ = 103.0f;
    std::string callsign_ = "NOVA-01";
};

} // namespace

int main(int argc, char** argv) {
    Matrix::EngineConfig cfg;
    cfg.appName = "CREST UI Showcase";
    cfg.window.width = 1280;
    cfg.window.height = 720;
    bool offscreen = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--headless") == 0) { cfg.headless = true; cfg.pacing.targetFps = 0; }
        else if (std::strcmp(argv[i], "--offscreen-test") == 0) {
            offscreen = true;
            cfg.headless = true;
            cfg.pacing.targetFps = 0;
            cfg.maxFrames = 16;
        }
        else if (std::strcmp(argv[i], "--frames") == 0 && (i + 1) < argc) {
            cfg.maxFrames = std::strtoull(argv[++i], nullptr, 10);
        }
    }
    UIShowcaseApp app(offscreen);
    Matrix::Engine engine;
    if (!engine.initialize(cfg, &app)) return 1;
    (void)engine.run();
    const bool ok = !offscreen || app.readbackOk();
    engine.shutdown();
    return ok ? 0 : 1;
}
