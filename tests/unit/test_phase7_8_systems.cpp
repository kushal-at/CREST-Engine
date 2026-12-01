#include "test_harness.hpp"

#include "matrix/navigation/navigation.hpp"
#include "matrix/networking/networking.hpp"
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

int main() {
    return MatrixTest::runAll("matrix_unit_phase7_8");
}
