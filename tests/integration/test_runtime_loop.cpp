#include "test_harness.hpp"

#include "matrix/core/engine.hpp"

namespace {

class CountingApp final : public Matrix::IApplication {
public:
    void onEvent(Matrix::Engine& engine, const Matrix::PlatformEvent& ev) override {
        if (ev.type == Matrix::PlatformEventType::KeyDown &&
            ev.data.key.key == Matrix::KeyCode::Escape) {
            sawEscape = true;
            engine.requestShutdown();
        }
    }

    void onFixedUpdate(Matrix::Engine& /*engine*/, double /*dt*/) override {
        ++fixedCalls;
    }

    void onUpdate(Matrix::Engine& /*engine*/, double /*dt*/) override {
        ++updateCalls;
    }

    void onRender(Matrix::Engine& /*engine*/, double /*alpha*/) override {
        ++renderCalls;
    }

    void onShutdown(Matrix::Engine& /*engine*/) noexcept override {
        shutdownCalled = true;
    }

    int fixedCalls = 0;
    int updateCalls = 0;
    int renderCalls = 0;
    bool sawEscape = false;
    bool shutdownCalled = false;
};

} // namespace

MATRIX_TEST(headless_engine_runs_fixed_frames_and_shuts_down) {
    Matrix::EngineConfig cfg;
    cfg.appName = "IntegrationTest";
    cfg.headless = true;
    cfg.logToConsole = false;
    cfg.pacing.targetFps = 0;
    cfg.maxFrames = 20;

    CountingApp app;
    Matrix::Engine engine;
    MATRIX_EXPECT_TRUE(engine.initialize(cfg, &app).isOk());
    MATRIX_EXPECT_TRUE(engine.run().isOk());

    const auto stats = engine.stats();
    MATRIX_EXPECT_EQ(stats.totalFrames, std::uint64_t{20});
    MATRIX_EXPECT_EQ(app.updateCalls, 20);
    MATRIX_EXPECT_EQ(app.renderCalls, 20);

    engine.shutdown();
    MATRIX_EXPECT_TRUE(app.shutdownCalled);
    MATRIX_EXPECT_TRUE(!engine.isInitialized());
}

MATRIX_TEST(synthetic_escape_event_triggers_clean_exit) {
    Matrix::EngineConfig cfg;
    cfg.appName = "SyntheticEscapeTest";
    cfg.headless = true;
    cfg.logToConsole = false;
    cfg.pacing.targetFps = 0;
    cfg.maxFrames = 100;

    CountingApp app;
    Matrix::Engine engine;
    MATRIX_EXPECT_TRUE(engine.initialize(cfg, &app).isOk());

    Matrix::PlatformEvent ev{};
    ev.type = Matrix::PlatformEventType::KeyDown;
    ev.data.key.key = Matrix::KeyCode::Escape;
    engine.platform()->pushSyntheticEvent(ev);

    MATRIX_EXPECT_TRUE(engine.run().isOk());
    MATRIX_EXPECT_TRUE(app.sawEscape);
    MATRIX_EXPECT_EQ(engine.stats().totalFrames, std::uint64_t{1});

    engine.shutdown();
}

int main() {
    return MatrixTest::runAll("matrix_integration_runtime");
}
