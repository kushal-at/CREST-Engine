#include "test_harness.hpp"

#include "matrix/core/asset_pack.hpp"
#include "matrix/core/clock.hpp"
#include "matrix/core/engine.hpp"
#include "matrix/core/event_bus.hpp"
#include "matrix/core/logger.hpp"
#include "matrix/core/result.hpp"
#include "matrix/platform/android_bridge.hpp"

#include <chrono>
#include <string>
#include <thread>
#include <vector>

MATRIX_TEST(result_value_and_error) {
    auto okRes = Matrix::Result<int>::ok(42);
    MATRIX_EXPECT_TRUE(okRes.isOk());
    MATRIX_EXPECT_EQ(okRes.value(), 42);

    auto errRes = Matrix::Result<int>::err(Matrix::ErrorCode::InvalidArgument, "bad arg");
    MATRIX_EXPECT_TRUE(errRes.isErr());
    MATRIX_EXPECT_EQ(errRes.error().code, Matrix::ErrorCode::InvalidArgument);
    MATRIX_EXPECT_EQ(errRes.error().message, std::string("bad arg"));

    auto voidOk = Matrix::Result<void>::ok();
    MATRIX_EXPECT_TRUE(voidOk.isOk());
}

MATRIX_TEST(clock_monotonic_and_tick) {
    Matrix::Clock clk;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    const double dt = clk.tick();
    MATRIX_EXPECT_TRUE(dt >= 0.002);
    MATRIX_EXPECT_TRUE(clk.elapsedSeconds() >= dt);
}

MATRIX_TEST(frame_pacer_fixed_step_and_spiral_clamp) {
    Matrix::FramePacerConfig cfg;
    cfg.fixedDeltaSeconds = 0.01;
    cfg.maxDeltaSeconds = 0.05;
    cfg.maxFixedStepsPerFrame = 4;
    cfg.targetFps = 0;

    Matrix::FramePacer pacer(cfg);
    std::this_thread::sleep_for(std::chrono::milliseconds(25));
    pacer.beginFrame();

    std::uint32_t steps = 0;
    while (pacer.consumeFixedStep()) {
        ++steps;
    }
    MATRIX_EXPECT_TRUE(steps >= 1 && steps <= 4);
    const auto metrics = pacer.endFrameAndPace();
    MATRIX_EXPECT_EQ(metrics.frameIndex, 0u);
    MATRIX_EXPECT_TRUE(metrics.fixedAlpha >= 0.0 && metrics.fixedAlpha <= 1.0);
}

MATRIX_TEST(logger_sink_and_filtering) {
    std::vector<std::string> captured;
    Matrix::Logger::setConsoleEnabled(false);
    Matrix::Logger::setMinLevel(Matrix::LogLevel::Warn);
    Matrix::Logger::setSink([&](const Matrix::LogRecord& rec) {
        captured.emplace_back(rec.message);
    });

    MATRIX_LOG_INFO("UnitTest", "should be filtered");
    MATRIX_LOG_WARN("UnitTest", "warning captured");
    MATRIX_LOG_ERROR("UnitTest", "error captured");

    Matrix::Logger::clearSink();
    Matrix::Logger::setMinLevel(Matrix::LogLevel::Info);
    Matrix::Logger::setConsoleEnabled(true);

    MATRIX_EXPECT_EQ(captured.size(), std::size_t{2});
    MATRIX_EXPECT_EQ(captured[0], std::string("warning captured"));
    MATRIX_EXPECT_EQ(captured[1], std::string("error captured"));
}

MATRIX_TEST(event_channel_dispatch_and_reentrant_enqueue) {
    Matrix::EventChannel<int> ch;
    int sum = 0;
    const auto id = ch.subscribe([&](int val) {
        sum += val;
        if (val == 1) {
            ch.enqueue(10); // deferred to next dispatchAll()
        }
    });

    ch.enqueue(1);
    ch.enqueue(2);
    ch.dispatchAll();
    MATRIX_EXPECT_EQ(sum, 3);
    MATRIX_EXPECT_EQ(ch.pendingCount(), std::size_t{1});

    ch.dispatchAll();
    MATRIX_EXPECT_EQ(sum, 13);
    ch.unsubscribe(id);
}

MATRIX_TEST(engine_step_passes_current_frame_dt) {
    struct DtApp final : Matrix::IApplication {
        std::vector<double> updateDts;
        void onUpdate(Matrix::Engine&, double dt) override {
            updateDts.push_back(dt);
        }
    } app;

    Matrix::Engine engine;
    Matrix::EngineConfig cfg;
    cfg.headless = true;
    cfg.logToConsole = false;
    cfg.pacing.targetFps = 0;
    cfg.maxFrames = 2;
    MATRIX_EXPECT_TRUE(engine.initialize(cfg, &app).isOk());

    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    MATRIX_EXPECT_TRUE(engine.step().isOk());
    MATRIX_EXPECT_EQ(app.updateDts.size(), std::size_t{1});
    // Current-frame clamped dt should immediately reflect the ~15ms elapsed before frame 0
    MATRIX_EXPECT_TRUE(app.updateDts[0] >= 0.008);
    engine.shutdown();
}

MATRIX_TEST(asset_vfs_fallback_hooks_and_android_paths) {
    Matrix::Android::setInternalDataPath("/data/data/com.crest.horizoncity/files");
    MATRIX_EXPECT_EQ(Matrix::Android::internalDataPath(),
                     std::string("/data/data/com.crest.horizoncity/files"));

    Matrix::AssetVFS::setFallbackHooks(
        [](const std::string& path) -> bool {
            return path == "android_virtual/config.json";
        },
        [](const std::string& path, std::size_t) -> Matrix::Result<std::vector<std::uint8_t>> {
            if (path == "android_virtual/config.json") {
                return Matrix::Result<std::vector<std::uint8_t>>::ok({'o', 'k'});
            }
            return Matrix::Result<std::vector<std::uint8_t>>::err(Matrix::ErrorCode::IoFailure, "Missing");
        });

    MATRIX_EXPECT_TRUE(Matrix::AssetVFS::exists("android_virtual/config.json"));
    auto bytes = Matrix::AssetVFS::readFile("android_virtual/config.json");
    MATRIX_EXPECT_TRUE(bytes.isOk());
    MATRIX_EXPECT_EQ(bytes.value().size(), std::size_t{2});
    MATRIX_EXPECT_EQ(bytes.value()[0], std::uint8_t{'o'});
    Matrix::AssetVFS::setFallbackHooks(nullptr, nullptr);
}

int main() {
    return MatrixTest::runAll("matrix_unit_core");
}
