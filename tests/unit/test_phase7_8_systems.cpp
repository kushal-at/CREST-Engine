#include "test_harness.hpp"

#include "matrix/navigation/navigation.hpp"
#if defined(MATRIX_HAS_NETWORKING)
#include "matrix/networking/networking.hpp"
#endif
#include "matrix/particles/particles.hpp"
#include "matrix/plugins/plugin_api.hpp"
#include "matrix/profiling/profiler.hpp"
#include "matrix/renderer/rhi_device.hpp"
#include "matrix/renderer2d/lighting2d.hpp"
#include "matrix/scripting/scripting.hpp"
#include "matrix/ui/ui.hpp"

#include <cstring>
#include <string>
#include <vector>

namespace {

class DummyPlugin final : public Matrix::Plugins::IPlugin {
public:
    explicit DummyPlugin(bool* unloaded) : unloaded_(unloaded) {
        manifest_.id = "matrix.sample.plugin";
        manifest_.version = "1.0.0";
        manifest_.apiVersion = Matrix::Plugins::kPluginApiVersion;
    }

    const Matrix::Plugins::PluginManifest& manifest() const noexcept override { return manifest_; }
    Matrix::Result<void> onLoad() override { loaded = true; return Matrix::Result<void>::ok(); }
    void onUpdate(double dt) override { accum += dt; }
    void onUnload() noexcept override {
        if (unloaded_) *unloaded_ = true;
    }

    bool loaded = false;
    double accum = 0.0;

private:
    Matrix::Plugins::PluginManifest manifest_;
    bool* unloaded_;
};

} // namespace

MATRIX_TEST(particles_and_lighting_render) {
    auto dev = Matrix::RHI::createRHIDevice({Matrix::RHI::BackendKind::Null}).value();
    Matrix::Renderer2D renderer(*dev);
    MATRIX_EXPECT_TRUE(renderer.initialize().isOk());

    Matrix::Particles::ParticleEmitter emitter;
    emitter.burst(50);
    emitter.update(0.1f);
    MATRIX_EXPECT_TRUE(emitter.activeCount() > 0);

    Matrix::Lighting2D lighting;
    lighting.lights.push_back({{0.0f, 0.0f}, 120.0f, Matrix::Color::amber(), 0.8f});

    Matrix::Camera2D cam;
    renderer.beginScene(cam);
    emitter.render(renderer);
    lighting.renderLightsOverlay(renderer, cam);
    MATRIX_EXPECT_TRUE(renderer.endScene().isOk());
    MATRIX_EXPECT_TRUE(renderer.stats().spritesSubmitted >= 50);
    renderer.shutdown();
}

MATRIX_TEST(runtime_ui_canvas_focus_and_click) {
    Matrix::UI::UICanvas ui;
    bool clicked = false;
    (void)ui.addPanel({10.0f, 10.0f, 240.0f, 120.0f});
    const auto btnId = ui.addButton("PLAY", {20.0f, 30.0f, 160.0f, 40.0f}, [&]() { clicked = true; });
    (void)ui.addProgressBar({20.0f, 85.0f, 160.0f, 16.0f}, 0.75f);

    Matrix::InputSystem input;
    input.beginFrame();
    Matrix::PlatformEvent tab{};
    tab.type = Matrix::PlatformEventType::KeyDown;
    tab.data.key.key = Matrix::KeyCode::Tab;
    input.processEvent(tab);
    ui.processInput(input, 1280, 720);
    MATRIX_EXPECT_EQ(ui.focusedId(), btnId);

    input.beginFrame();
    Matrix::PlatformEvent enter{};
    enter.type = Matrix::PlatformEventType::KeyDown;
    enter.data.key.key = Matrix::KeyCode::Enter;
    input.processEvent(enter);
    ui.processInput(input, 1280, 720);
    MATRIX_EXPECT_TRUE(clicked);
}

MATRIX_TEST(scripting_vm_and_visual_graph) {
    Matrix::Scene scene("ScriptScene");
    auto player = scene.createEntity("Player");

    Matrix::Scripting::ScriptVM vm;
    MATRIX_EXPECT_TRUE(vm.loadScript(
        "let speed = 100\n"
        "let dx = speed * dt\n"
        "move_entity Player dx 0\n").isOk());
    MATRIX_EXPECT_TRUE(vm.execute(scene, 0.5f).isOk());
    MATRIX_EXPECT_TRUE(std::abs(scene.world().get<Matrix::ECS::Transform2D>(player).position.x - 50.0f) < 1e-3f);

    Matrix::Scripting::VisualGraph vg;
    vg.nodes.push_back({0, Matrix::Scripting::VisualNodeKind::OnUpdate, "", 0.0f, 0.0f, 1, -1, false});
    vg.nodes.push_back({1, Matrix::Scripting::VisualNodeKind::MoveEntity, "Player", 20.0f, 0.0f, 2, -1, true});
    vg.nodes.push_back({2, Matrix::Scripting::VisualNodeKind::DebugPrint, "Moved", 0.0f, 0.0f, -1, -1, false});

    bool hitBp = false;
    bool sawPrint = false;
    MATRIX_EXPECT_TRUE(vg.executeFromEvent(
        Matrix::Scripting::VisualNodeKind::OnUpdate, scene, 1.0f,
        [&](std::uint32_t id) { if (id == 1) hitBp = true; },
        [&](const std::string& msg) { if (msg == "Moved") sawPrint = true; }).isOk());
    MATRIX_EXPECT_TRUE(hitBp && sawPrint);
}

MATRIX_TEST(navigation_astar_quadtree_and_rng) {
    Matrix::Navigation::NavGrid grid(10, 10, 32.0f);
    for (int y = 0; y < 8; ++y) {
        grid.setBlocked(4, y, true);
    }
    const auto path = grid.findPath({1, 2}, {7, 2}, true);
    MATRIX_EXPECT_TRUE(!path.empty());
    MATRIX_EXPECT_EQ(path.front().x, 1);
    MATRIX_EXPECT_EQ(path.back().x, 7);

    Matrix::Navigation::Quadtree2D qt({0.0f, 0.0f, 1000.0f, 1000.0f});
    qt.insert({42, {100.0f, 100.0f, 32.0f, 32.0f}});
    qt.insert({99, {800.0f, 800.0f, 32.0f, 32.0f}});
    const auto hits = qt.query({90.0f, 90.0f, 64.0f, 64.0f});
    MATRIX_EXPECT_EQ(hits.size(), std::size_t{1});
    MATRIX_EXPECT_EQ(hits[0], std::uint64_t{42});

    Matrix::Navigation::DeterministicRng r1(12345);
    Matrix::Navigation::DeterministicRng r2(12345);
    MATRIX_EXPECT_EQ(r1.nextU64(), r2.nextU64());
}

MATRIX_TEST(profiler_plugins_and_networking) {
    Matrix::Profiling::Profiler::instance().clear();
    {
        MATRIX_PROFILE_SCOPE("TestZone");
        Matrix::Profiling::Profiler::instance().recordFrameMs(4.2);
        Matrix::Profiling::Profiler::instance().recordFrameMs(6.4);
    }
    const auto sum = Matrix::Profiling::Profiler::instance().summarizeFrames();
    MATRIX_EXPECT_EQ(sum.sampleCount, std::size_t{2});
    MATRIX_EXPECT_TRUE(Matrix::Profiling::Profiler::instance().exportChromeTraceJson().find("TestZone") != std::string::npos);

    bool unloaded = false;
    {
        Matrix::Plugins::PluginManager pm;
        MATRIX_EXPECT_TRUE(pm.registerPlugin(std::make_unique<DummyPlugin>(&unloaded)).isOk());
        pm.updateAll(0.016);
        MATRIX_EXPECT_EQ(pm.pluginCount(), std::size_t{1});
    }
    MATRIX_EXPECT_TRUE(unloaded);

#if defined(MATRIX_HAS_NETWORKING)
    Matrix::Networking::NetworkPeer client;
    Matrix::Networking::NetworkPeer server;
    const char* msg = "MATRIX_PING";
    MATRIX_EXPECT_TRUE(client.sendToLoopback(
        server, Matrix::Networking::DeliveryMode::Reliable,
        reinterpret_cast<const std::uint8_t*>(msg), std::strlen(msg)).isOk());

    std::vector<std::uint8_t> out;
    Matrix::Networking::PacketHeader hdr{};
    MATRIX_EXPECT_TRUE(server.pollPacket(out, &hdr));
    MATRIX_EXPECT_EQ(hdr.sequence, std::uint16_t{1});
    MATRIX_EXPECT_EQ(std::string(out.begin(), out.end()), std::string("MATRIX_PING"));

    // Reliable retransmit recovery under 100% initial loss
    Matrix::Networking::NetworkPeer lossySender;
    Matrix::Networking::NetworkPeer reliableReceiver;
    lossySender.setSimulation({1.0f, 0.0f, 240});
    const char* relMsg = "MUST_ARRIVE";
    MATRIX_EXPECT_TRUE(lossySender.sendToLoopback(
        reliableReceiver, Matrix::Networking::DeliveryMode::Reliable,
        reinterpret_cast<const std::uint8_t*>(relMsg), std::strlen(relMsg)).isOk());
    MATRIX_EXPECT_EQ(lossySender.stats().packetsDroppedSimulated, std::uint64_t{1});
    MATRIX_EXPECT_EQ(lossySender.pendingReliableCount(), std::size_t{1});
    MATRIX_EXPECT_TRUE(!reliableReceiver.pollPacket(out));

    MATRIX_EXPECT_EQ(lossySender.flushRetransmits(0), std::size_t{1});
    MATRIX_EXPECT_TRUE(reliableReceiver.pollPacket(out));
    MATRIX_EXPECT_EQ(std::string(out.begin(), out.end()), std::string("MUST_ARRIVE"));

    // Receiver sends packet back carrying ack so sender clears pendingReliable_
    const char* ackMsg = "ACK";
    MATRIX_EXPECT_TRUE(reliableReceiver.sendToLoopback(
        lossySender, Matrix::Networking::DeliveryMode::Unreliable,
        reinterpret_cast<const std::uint8_t*>(ackMsg), std::strlen(ackMsg)).isOk());
    MATRIX_EXPECT_TRUE(lossySender.pollPacket(out));
    MATRIX_EXPECT_EQ(lossySender.pendingReliableCount(), std::size_t{0});
#endif
}

MATRIX_TEST(script_repeat_and_nav_no_corner_cutting) {
    Matrix::Scene scene;
    auto hero = scene.createEntity("Hero");
    Matrix::Scripting::ScriptVM vm;
    MATRIX_EXPECT_TRUE(vm.loadScript(
        "let x = 0\n"
        "repeat 4 {\n"
        "  set x = x + 3\n"
        "  move_entity Hero 2 0\n"
        "}\n").isOk());
    MATRIX_EXPECT_TRUE(vm.execute(scene, 0.016f).isOk());
    MATRIX_EXPECT_TRUE(std::abs(vm.getVar("x") - 12.0) < 1e-6);
    MATRIX_EXPECT_TRUE(std::abs(scene.world().get<Matrix::ECS::Transform2D>(hero).position.x - 8.0f) < 1e-4f);

    // NavGrid diagonal corner cutting guard:
    // (0,0) -> (1,1) with blocked (1,0) and (0,1) cannot teleport diagonally between touching corners
    Matrix::Navigation::NavGrid grid(3, 3, 16.0f);
    grid.setBlocked(1, 0, true);
    grid.setBlocked(0, 1, true);
    const auto blockedDiag = grid.findPath({0, 0}, {1, 1}, true);
    for (std::size_t i = 1; i < blockedDiag.size(); ++i) {
        const int dx = blockedDiag[i].x - blockedDiag[i - 1].x;
        const int dy = blockedDiag[i].y - blockedDiag[i - 1].y;
        // Must go around via (0,2)? No, (0,1) is blocked too -> actually wait: (0,0) is completely sealed on N/E/S/W!
        MATRIX_EXPECT_TRUE(dx == 0 || dy == 0);
    }
    MATRIX_EXPECT_TRUE(blockedDiag.empty());
}

#if defined(MATRIX_HAS_NETWORKING)
MATRIX_TEST(networking_duplicate_suppression_and_retry_expiration) {
    Matrix::Networking::NetworkPeer sender;
    Matrix::Networking::NetworkPeer receiver;
    // Drop simulation off: send packet and also duplicate-deliver its encoded bytes to verify dedup
    const char* msg = "DEDUP_TEST";
    const auto encoded = Matrix::Networking::NetworkPeer::encodePacket(
        {Matrix::Networking::kPacketMagic, 7u, 0u, 0u, Matrix::Networking::DeliveryMode::Reliable, 10u},
        reinterpret_cast<const std::uint8_t*>(msg), 10u);

    // Feed twice by simulating a lossy retry after delivery through flushRetransmits
    sender.setSimulation({1.0f, 0.0f, 240});
    MATRIX_EXPECT_TRUE(sender.sendToLoopback(
        receiver, Matrix::Networking::DeliveryMode::Reliable,
        reinterpret_cast<const std::uint8_t*>(msg), std::strlen(msg)).isOk());
    // Retry twice with 0 timeout: expires after maxRetries=2
    MATRIX_EXPECT_EQ(sender.flushRetransmits(0, 2u), std::size_t{1});
    MATRIX_EXPECT_EQ(sender.flushRetransmits(0, 2u), std::size_t{1});
    // Receiver should receive first packet once
    std::vector<std::uint8_t> out;
    MATRIX_EXPECT_TRUE(receiver.pollPacket(out));
    // Duplicate packet already delivered before ack arrived is suppressed
    MATRIX_EXPECT_TRUE(!receiver.pollPacket(out));
    MATRIX_EXPECT_EQ(receiver.stats().packetsDroppedDuplicate, std::uint64_t{1});

    // Next flush exceeds maxRetries=2 and expires the unacked reliable entry cleanly
    MATRIX_EXPECT_EQ(sender.flushRetransmits(0, 2u), std::size_t{0});
    MATRIX_EXPECT_EQ(sender.pendingReliableCount(), std::size_t{0});
    MATRIX_EXPECT_EQ(sender.stats().packetsExpired, std::uint64_t{1});
    (void)encoded;
}
#endif

MATRIX_TEST(math2d_and_text_measurement) {
    const float rad90 = Matrix::Math::degToRad(90.0f);
    MATRIX_EXPECT_TRUE(std::abs(rad90 - Matrix::Math::kPi * 0.5f) < 1e-4f);
    MATRIX_EXPECT_TRUE(std::abs(Matrix::Math::radToDeg(rad90) - 90.0f) < 1e-3f);
    MATRIX_EXPECT_TRUE(std::abs(Matrix::Math::lerp(10.0f, 30.0f, 0.25f) - 15.0f) < 1e-4f);
    MATRIX_EXPECT_TRUE(std::abs(Matrix::Math::inverseLerp(10.0f, 30.0f, 15.0f) - 0.25f) < 1e-4f);

    // Frame-rate independent damp: 1 step of 0.1s vs 10 steps of 0.01s must match closely
    const float single = Matrix::Math::damp(100.0f, 0.0f, 8.0f, 0.1f);
    float stepped = 100.0f;
    for (int i = 0; i < 10; ++i) {
        stepped = Matrix::Math::damp(stepped, 0.0f, 8.0f, 0.01f);
    }
    MATRIX_EXPECT_TRUE(std::abs(single - stepped) < 1e-3f);

    // Shortest signed angle difference across pi wraparound
    const float diff = Matrix::Math::angleDiff(3.0f, -3.0f);
    MATRIX_EXPECT_TRUE(std::abs(diff - (Matrix::Math::kTwoPi - 6.0f)) < 1e-3f);

    Matrix::Vec2 v{3.0f, 4.0f};
    MATRIX_EXPECT_TRUE(std::abs(v.length() - 5.0f) < 1e-4f);
    v += Matrix::Vec2{3.0f, 4.0f};
    MATRIX_EXPECT_TRUE(std::abs(v.clampLength(5.0f).length() - 5.0f) < 1e-4f);

    const Matrix::RectF r{10.0f, 20.0f, 100.0f, 50.0f};
    MATRIX_EXPECT_TRUE(r.contains(Matrix::Vec2{50.0f, 40.0f}));
    MATRIX_EXPECT_TRUE(!r.contains(Matrix::Vec2{5.0f, 40.0f}));
    MATRIX_EXPECT_TRUE(r.intersects({90.0f, 60.0f, 40.0f, 40.0f}));

    MATRIX_EXPECT_EQ(Matrix::Renderer2D::measureText("", 2.0f).x, 0.0f);
    const Matrix::Vec2 hello = Matrix::Renderer2D::measureText("HELLO", 2.0f);
    MATRIX_EXPECT_TRUE(std::abs(hello.x - 58.0f) < 1e-3f);
    MATRIX_EXPECT_TRUE(std::abs(hello.y - 14.0f) < 1e-3f);
    const Matrix::Vec2 multiline = Matrix::Renderer2D::measureText("AB\nCDE", 1.0f);
    MATRIX_EXPECT_TRUE(std::abs(multiline.x - 17.0f) < 1e-3f);
    MATRIX_EXPECT_TRUE(std::abs(multiline.y - 16.0f) < 1e-3f);
}

MATRIX_TEST(ui_canvas_stacks_anchors_and_immediate_ui) {
    Matrix::UI::UICanvas ui;
    ui.setCoordinateSpace(Matrix::UI::CoordinateSpace::ScreenTopLeft);

    const auto topRight = ui.addPanel({20.0f, 10.0f, 120.0f, 40.0f}, Matrix::UI::Anchor::TopRight);
    const auto vstack = ui.addVStack({20.0f, 20.0f, 220.0f, 200.0f},
                                     10.0f,
                                     Matrix::UI::UIEdgeInsets::all(10.0f),
                                     Matrix::UI::Anchor::TopLeft);
    bool btnFired = false;
    const auto btn = ui.addButton("OK", {0.0f, 0.0f, 0.0f, 36.0f}, [&]() { btnFired = true; },
                                  Matrix::UI::Anchor::TopLeft, vstack);
    float sliderVal = 0.0f;
    const auto sld = ui.addSlider({0.0f, 0.0f, 0.0f, 24.0f}, 0.2f,
                                  [&](float v) { sliderVal = v; },
                                  Matrix::UI::Anchor::TopLeft, vstack);

    ui.layout(1280, 720);
    const auto* trWidget = ui.findWidget(topRight);
    const auto* btnWidget = ui.findWidget(btn);
    const auto* sldWidget = ui.findWidget(sld);
    MATRIX_EXPECT_TRUE(trWidget != nullptr && btnWidget != nullptr && sldWidget != nullptr);
    MATRIX_EXPECT_TRUE(std::abs(trWidget->resolvedRect.x - 1140.0f) < 1e-2f);
    MATRIX_EXPECT_TRUE(std::abs(btnWidget->resolvedRect.x - 30.0f) < 1e-2f);
    MATRIX_EXPECT_TRUE(std::abs(btnWidget->resolvedRect.y - 30.0f) < 1e-2f);
    MATRIX_EXPECT_TRUE(std::abs(btnWidget->resolvedRect.width - 200.0f) < 1e-2f);
    MATRIX_EXPECT_TRUE(std::abs(sldWidget->resolvedRect.y - 76.0f) < 1e-2f);

    auto sendMouse = [](Matrix::InputSystem& inp, float x, float y, bool leftDown, bool wasDown) {
        inp.beginFrame();
        Matrix::PlatformEvent mv{};
        mv.type = Matrix::PlatformEventType::MouseMoved;
        mv.data.mouseMove.x = x;
        mv.data.mouseMove.y = y;
        inp.processEvent(mv);
        if (leftDown != wasDown) {
            Matrix::PlatformEvent btn{};
            btn.type = leftDown ? Matrix::PlatformEventType::MouseButtonDown : Matrix::PlatformEventType::MouseButtonUp;
            btn.data.mouseButton.button = Matrix::MouseButton::Left;
            btn.data.mouseButton.x = x;
            btn.data.mouseButton.y = y;
            inp.processEvent(btn);
        }
    };

    Matrix::InputSystem input;
    sendMouse(input, 60.0f, 45.0f, true, false);
    ui.processInput(input, 1280, 720);
    MATRIX_EXPECT_TRUE(btnFired);

    // Release mouse, then press on slider and drag outside vertical slider bounds
    sendMouse(input, 60.0f, 45.0f, false, true);
    ui.processInput(input, 1280, 720);

    sendMouse(input, 130.0f, 88.0f, true, false);
    ui.processInput(input, 1280, 720);

    sendMouse(input, 230.0f, 300.0f, true, true);
    ui.processInput(input, 1280, 720);
    MATRIX_EXPECT_TRUE(std::abs(sliderVal - 1.0f) < 1e-2f);

    // ImmediateUI stack + toggle + slider
    auto dev = Matrix::RHI::createRHIDevice({Matrix::RHI::BackendKind::Null}).value();
    Matrix::Renderer2D dummyR2d(*dev);
    MATRIX_EXPECT_TRUE(dummyR2d.initialize().isOk());
    Matrix::UI::ImmediateUI imm;
    bool tog = false;
    float sens = 0.5f;

    sendMouse(input, 100.0f, 80.0f, false, true);
    sendMouse(input, 100.0f, 80.0f, true, false);
    dummyR2d.beginScene(Matrix::Camera2D{});
    imm.beginFrame(input, 1280, 720, Matrix::UI::CoordinateSpace::ScreenTopLeft);
    imm.pushVStack({20.0f, 20.0f, 240.0f, 240.0f}, 8.0f, Matrix::UI::UIEdgeInsets::all(8.0f));
    const auto slot1 = imm.nextSlot(36.0f);
    const auto slot2 = imm.nextSlot(36.0f);
    const auto slot3 = imm.nextSlot(40.0f);
    const bool clicked = imm.button(dummyR2d, Matrix::UI::ImmediateUI::hashId("play"), slot1, "PLAY");
    const bool toggled = imm.toggle(dummyR2d, Matrix::UI::ImmediateUI::hashId("vsync"), slot2, "VSYNC", tog);
    const bool slid = imm.slider(dummyR2d, Matrix::UI::ImmediateUI::hashId("sens"), slot3, "SENS", sens, 0.0f, 2.0f);
    imm.popLayout();
    imm.endFrame();
    MATRIX_EXPECT_TRUE(dummyR2d.endScene().isOk());
    dummyR2d.shutdown();
    MATRIX_EXPECT_TRUE(!clicked && toggled && tog && !slid);
}

MATRIX_TEST(ui_sdf_fonts_widgets_and_d3d12_smoke) {
    // 1. InputSystem TextInput buffering
    Matrix::InputSystem inp;
    inp.beginFrame();
    Matrix::PlatformEvent txt{};
    txt.type = Matrix::PlatformEventType::TextInput;
    txt.data.text.codepoint = 'A';
    inp.processEvent(txt);
    txt.data.text.codepoint = '7';
    inp.processEvent(txt);
    MATRIX_EXPECT_EQ(inp.textInputCodepoints().size(), std::size_t{2});
    MATRIX_EXPECT_EQ(inp.textInputCodepoints()[0], std::uint32_t{'A'});
    inp.beginFrame();
    MATRIX_EXPECT_EQ(inp.textInputCodepoints().size(), std::size_t{0});

    // 2. D3D12 (or Null fallback) SDF Shapes + TrueType Fonts + Modern Game Widgets
    Matrix::RHI::DeviceDesc devDesc;
    devDesc.backend = Matrix::RHI::BackendKind::Direct3D12;
    devDesc.width = 640;
    devDesc.height = 360;
    auto devRes = Matrix::RHI::createRHIDevice(devDesc);
    if (!devRes) {
        devDesc.backend = Matrix::RHI::BackendKind::Null;
        devRes = Matrix::RHI::createRHIDevice(devDesc);
    }
    MATRIX_EXPECT_TRUE(devRes.isOk());
    auto dev = std::move(devRes).value();

    Matrix::Renderer2D r2d(*dev);
    MATRIX_EXPECT_TRUE(r2d.initialize().isOk());

    Matrix::UI::ImmediateUI ui;
    ui.setStylePreset(Matrix::UI::UIStylePreset::ModernSlate);
    ui.ensureFonts(r2d);
    MATRIX_EXPECT_TRUE(ui.fontForRole(Matrix::UI::FontRole::Body).isValid());
    const Matrix::Vec2 m = ui.measureFontText(Matrix::UI::FontRole::Heading, "CREST Framework");
    MATRIX_EXPECT_TRUE(m.x > 40.0f && m.y > 10.0f);

    // Higher-resolution atlases must not double layout or tabular digit advances.
    Matrix::UI::UIFont nativeFont;
    Matrix::UI::UIFont denseFont;
    Matrix::UI::UIFontDesc fontDesc;
    fontDesc.pixelSize = 34.0f;
    fontDesc.tabularNumbers = true;
    MATRIX_EXPECT_TRUE(nativeFont.initialize(r2d, fontDesc).isOk());
    fontDesc.rasterScale = 2;
    MATRIX_EXPECT_TRUE(denseFont.initialize(r2d, fontDesc).isOk());
    const auto nativeSize = nativeFont.measure("CITADEL 0123456789");
    const auto denseSize = denseFont.measure("CITADEL 0123456789");
    MATRIX_EXPECT_TRUE(denseSize.x > nativeSize.x * 0.85f && denseSize.x < nativeSize.x * 1.15f);
    MATRIX_EXPECT_TRUE(denseSize.y > nativeSize.y * 0.85f && denseSize.y < nativeSize.y * 1.15f);
    MATRIX_EXPECT_EQ(denseFont.measure("1111").x, denseFont.measure("8888").x);
    nativeFont.shutdown(&r2d);
    denseFont.shutdown(&r2d);

    // Built-in Android/non-Win32 fallback font must produce distinct glyph geometry, not blank blocks.
    Matrix::UI::UIFont fallbackFont;
    Matrix::UI::UIFontDesc fbDesc;
    fbDesc.pixelSize = 20.0f;
    fbDesc.forceBuiltinFallback = true;
    MATRIX_EXPECT_TRUE(fallbackFont.initialize(r2d, fbDesc).isOk());
    const auto* gI = fallbackFont.findGlyph('I');
    const auto* gW = fallbackFont.findGlyph('W');
    MATRIX_EXPECT_TRUE(gI != nullptr && gW != nullptr && gI->valid && gW->valid);
    MATRIX_EXPECT_TRUE(gI->uv.x != gW->uv.x || gI->uv.y != gW->uv.y);
    fallbackFont.shutdown(&r2d);

    Matrix::Camera2D cam;
    cam.setViewport(640, 360);
    cam.position = {320.0f, 180.0f};

    int activeTab = 0;
    int segOpt = 1;
    int dropSel = 0;
    std::string callsign = "NOVA";
    bool modalOpen = false;

    // Simulate click on Tab 2
    inp.beginFrame();
    Matrix::PlatformEvent mv{};
    mv.type = Matrix::PlatformEventType::MouseMoved;
    mv.data.mouseMove = {260.0f, 36.0f};
    inp.processEvent(mv);
    Matrix::PlatformEvent md{};
    md.type = Matrix::PlatformEventType::MouseButtonDown;
    md.data.mouseButton = {Matrix::MouseButton::Left, 260.0f, 36.0f};
    inp.processEvent(md);

    r2d.beginScene(cam);
    ui.beginFrame(inp, 640, 360, Matrix::UI::CoordinateSpace::ScreenTopLeft, 0.016f);
    ui.card(r2d, {16.0f, 16.0f, 608.0f, 328.0f}, "SETTINGS", "Graphics & Gameplay", 20);
    const bool tabChanged = ui.tabBar(r2d, Matrix::UI::ImmediateUI::hashId("t"),
                                      {24.0f, 22.0f, 400.0f, 34.0f},
                                      {"VIDEO", "AUDIO", "INPUT"}, activeTab, 22);
    (void)ui.segmentedControl(r2d, Matrix::UI::ImmediateUI::hashId("s"),
                              {32.0f, 82.0f, 260.0f, 34.0f}, {"Low", "High", "Ultra"}, segOpt, 22);
    (void)ui.dropdown(r2d, Matrix::UI::ImmediateUI::hashId("d"),
                      {32.0f, 128.0f, 260.0f, 34.0f}, {"Fullscreen", "Borderless"}, dropSel, "Mode", 22);
    (void)ui.textInput(r2d, Matrix::UI::ImmediateUI::hashId("in"),
                       {32.0f, 174.0f, 260.0f, 34.0f}, callsign, "Name", 16u, 22);
    ui.statBar(r2d, {32.0f, 224.0f, 240.0f, 12.0f}, 0.72f, 0.90f, ui.theme.successColor, 5u, -0.14f, 22);
    ui.radialGauge(r2d, {490.0f, 165.0f}, 42.0f, 6.0f, 0.75f, "75%", "ULT", {}, 22);
    const auto sv = ui.beginScrollView(r2d, Matrix::UI::ImmediateUI::hashId("sv"),
                                       {320.0f, 225.0f, 280.0f, 95.0f}, 180.0f, 22);
    ui.drawFontText(r2d, Matrix::UI::FontRole::Body, "Clipped row", {sv.x + 8.0f, sv.y + 8.0f, 200.0f, 24.0f},
                    ui.theme.textColor, Matrix::UI::HAlign::Left, Matrix::UI::VAlign::Center, 1.0f, 23);
    ui.endScrollView(r2d);
    (void)ui.beginModal(r2d, Matrix::UI::ImmediateUI::hashId("m"), "Confirm", 300.0f, 150.0f, modalOpen, 80);
    ui.endModal(r2d);

    // 3. UIAssetPack + GTA/Palworld borderless menuItem, radialWheel, and sculpted abilitySlot
    ui.ensureAssets(r2d);
    MATRIX_EXPECT_TRUE(ui.assets().isValid());
    int wheelIdx = 0;
    static const std::vector<Matrix::UI::RadialWheelItem> kWheel = {
        {"RIFLE", "PRIMARY", Matrix::UI::UIIcon::Rifle, ui.theme.accent},
        {"SHIELD", "BARRIER", Matrix::UI::UIIcon::Shield, ui.theme.successColor},
        {"BOLT", "OVERDRIVE", Matrix::UI::UIIcon::Bolt, ui.theme.accentSecondary},
    };
    (void)ui.menuItem(r2d, Matrix::UI::ImmediateUI::hashId("mi"), {24.0f, 260.0f, 220.0f, 34.0f},
                      "RESUME", "READY", Matrix::UI::UIIcon::Play, true, 22);
    (void)ui.radialWheel(r2d, Matrix::UI::ImmediateUI::hashId("rw"), {490.0f, 240.0f}, 36.0f, 78.0f, kWheel, wheelIdx, 30);
    (void)ui.abilitySlot(r2d, Matrix::UI::ImmediateUI::hashId("ab"), {540.0f, 260.0f, 52.0f, 52.0f},
                         "E", Matrix::UI::UIIcon::Shield, 0.25f, 2, true, true, std::nullopt, 22);

    ui.pushToast("Saved", Matrix::UI::ToastKind::Success);
    ui.endFrame(r2d);
    MATRIX_EXPECT_TRUE(r2d.endScene().isOk());
    MATRIX_EXPECT_TRUE(tabChanged && activeTab == 1);

    if (devDesc.backend == Matrix::RHI::BackendKind::Direct3D12) {
        std::vector<std::uint8_t> rgba;
        std::uint32_t rw = 0, rh = 0;
        MATRIX_EXPECT_TRUE(dev->readbackBackbuffer(rgba, rw, rh).isOk());
        MATRIX_EXPECT_EQ(rw, 640u);
        MATRIX_EXPECT_EQ(rh, 360u);
        bool varied = false;
        for (std::size_t i = 4; i < rgba.size(); i += 4) {
            if (rgba[i] != rgba[0] || rgba[i + 1] != rgba[1] || rgba[i + 2] != rgba[2]) {
                varied = true;
                break;
            }
        }
        MATRIX_EXPECT_TRUE(varied);
    }

    r2d.shutdown();
}

MATRIX_TEST(script_vm_empty_repeat_and_nonfinite_sandbox) {
    Matrix::Scene scene;
    Matrix::Scripting::ScriptVM vm;

    // Empty loop must still consume sandbox instruction budget and terminate cleanly
    MATRIX_EXPECT_TRUE(vm.loadScript("repeat 10000000 {\n}\n").isOk());
    MATRIX_EXPECT_TRUE(!vm.execute(scene, 0.016f).isOk());

    // Overflowing floating-point count must be rejected safely
    MATRIX_EXPECT_TRUE(vm.loadScript("repeat 1e308 {\n  let a = 1\n}\n").isOk());
    MATRIX_EXPECT_TRUE(!vm.execute(scene, 0.016f).isOk());

    // Non-finite division result must also be rejected as repeat count
    MATRIX_EXPECT_TRUE(vm.loadScript("repeat NaN {\n}\n").isOk());
    MATRIX_EXPECT_TRUE(!vm.execute(scene, 0.016f).isOk());
}

int main() {
    return MatrixTest::runAll("matrix_unit_phase7_8");
}
