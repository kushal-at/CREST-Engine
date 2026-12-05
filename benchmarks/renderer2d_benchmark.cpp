#include "matrix/core/clock.hpp"
#include "matrix/renderer/rhi_device.hpp"
#include "matrix/renderer2d/camera2d.hpp"
#include "matrix/renderer2d/renderer2d.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <numeric>
#include <vector>

namespace {

struct PercentileSummary {
    double meanMs = 0.0;
    double p50Ms = 0.0;
    double p95Ms = 0.0;
    double p99Ms = 0.0;
    double maxMs = 0.0;
};

PercentileSummary summarize(std::vector<double> samples) {
    PercentileSummary s;
    if (samples.empty()) {
        return s;
    }
    std::sort(samples.begin(), samples.end());
    const double sum = std::accumulate(samples.begin(), samples.end(), 0.0);
    s.meanMs = sum / static_cast<double>(samples.size());
    auto atPct = [&](double pct) -> double {
        const std::size_t idx = static_cast<std::size_t>(
            std::min<double>(static_cast<double>(samples.size() - 1),
                             pct * static_cast<double>(samples.size() - 1)));
        return samples[idx];
    };
    s.p50Ms = atPct(0.50);
    s.p95Ms = atPct(0.95);
    s.p99Ms = atPct(0.99);
    s.maxMs = samples.back();
    return s;
}

enum class WorkloadStatus {
    Passed,
    Skipped,
    Failed
};

WorkloadStatus runWorkload(Matrix::RHI::BackendKind backend,
                           const char* label,
                           int spriteCount,
                           bool animated,
                           int warmupFrames,
                           int measuredFrames) {
    Matrix::RHI::DeviceDesc desc;
    desc.backend = backend;
    desc.nativeWindowHandle = nullptr;
    desc.width = 1920;
    desc.height = 1080;
    desc.vsync = false;

    auto devRes = Matrix::RHI::createRHIDevice(desc);
    if (!devRes) {
        std::printf("[%s] SKIPPED: %s\n", label, devRes.error().message.c_str());
        return WorkloadStatus::Skipped;
    }
    auto dev = std::move(devRes).value();

    Matrix::Renderer2D renderer(*dev);
    if (!renderer.initialize()) {
        std::printf("[%s] Renderer2D init failed\n", label);
        return WorkloadStatus::Failed;
    }

    auto texRes = renderer.createCheckerTexture(32, 32, 8,
                                                Matrix::Color::cyan(),
                                                Matrix::Color::blue());
    if (!texRes) {
        std::printf("[%s] createCheckerTexture failed: %s\n", label, texRes.error().message.c_str());
        renderer.shutdown();
        return WorkloadStatus::Failed;
    }
    auto tex = texRes.value();

    Matrix::Camera2D cam;
    cam.setViewport(1920, 1080);

    std::vector<double> frameMs;
    frameMs.reserve(static_cast<std::size_t>(measuredFrames));

    Matrix::Renderer2DStats lastStats{};
    const int totalFrames = warmupFrames + measuredFrames;
    bool workloadOk = true;

    for (int f = 0; f < totalFrames; ++f) {
        Matrix::Clock frameClock;
        const float t = static_cast<float>(f) * 0.016f;

        renderer.beginScene(cam, Matrix::SortMode::LayerAndTexture);
        for (int i = 0; i < spriteCount; ++i) {
            Matrix::SpriteDesc s;
            s.texture = tex;
            const float x = static_cast<float>((i % 320) * 6 - 960);
            const float y = static_cast<float>((i / 320) * 6 - 540);
            s.position = {x, y};
            s.size = {8.0f, 8.0f};
            s.rotationRadians = animated ? (t + static_cast<float>(i & 15) * 0.1f) : 0.0f;
            s.color = Matrix::Color::white();
            renderer.drawSprite(s);
        }
        auto res = renderer.endScene();
        if (!res) {
            std::printf("[%s] endScene failed: %s\n", label, res.error().message.c_str());
            workloadOk = false;
            break;
        }
        const double elapsedMs = frameClock.elapsedSeconds() * 1000.0;
        lastStats = renderer.stats();

        if (f >= warmupFrames) {
            frameMs.push_back(elapsedMs);
        }
    }

    const auto summary = summarize(std::move(frameMs));
    const double spritesPerSec =
        summary.meanMs > 0.0 ? (static_cast<double>(spriteCount) * 1000.0 / summary.meanMs) : 0.0;

    std::printf(
        "%-36s | backend=%-12s | sprites=%6d | draws=%2llu | mean=%6.3fms | P50=%6.3fms | P95=%6.3fms | P99=%6.3fms | max=%6.3fms | gpuLast=%6.3fms | %.2fM sprites/s\n",
        label,
        dev->adapterName(),
        spriteCount,
        static_cast<unsigned long long>(lastStats.drawCalls),
        summary.meanMs,
        summary.p50Ms,
        summary.p95Ms,
        summary.p99Ms,
        summary.maxMs,
        lastStats.gpuFrameMs,
        spritesPerSec / 1'000'000.0);

    renderer.destroyTexture(tex);
    renderer.shutdown();
    return workloadOk ? WorkloadStatus::Passed : WorkloadStatus::Failed;
}

} // namespace

int main(int argc, char** argv) {
    int frames = 100;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--frames") == 0 && (i + 1) < argc) {
            frames = std::max(10, std::atoi(argv[++i]));
        }
    }

    std::printf("Matrix Engine Phase 2 Renderer2D Benchmark (warmup=20, measured=%d)\n", frames);
    int passed = 0;
    int skipped = 0;
    int failed = 0;
    auto record = [&](WorkloadStatus st) {
        if (st == WorkloadStatus::Passed) ++passed;
        else if (st == WorkloadStatus::Skipped) ++skipped;
        else ++failed;
    };
    record(runWorkload(Matrix::RHI::BackendKind::Null, "1k_animated_sprites_null", 1000, true, 20, frames));
    record(runWorkload(Matrix::RHI::BackendKind::Null, "10k_animated_sprites_null", 10000, true, 20, frames));
    record(runWorkload(Matrix::RHI::BackendKind::Null, "100k_simple_sprites_null", 100000, false, 10, std::min(frames, 30)));

#if defined(_WIN32)
    record(runWorkload(Matrix::RHI::BackendKind::Direct3D12, "1k_animated_sprites_d3d12", 1000, true, 20, frames));
    record(runWorkload(Matrix::RHI::BackendKind::Direct3D12, "10k_animated_sprites_d3d12", 10000, true, 20, frames));
    record(runWorkload(Matrix::RHI::BackendKind::Direct3D12, "100k_simple_sprites_d3d12", 100000, false, 10, std::min(frames, 30)));
#endif
    std::printf("Summary: passed=%d, skipped=%d, failed=%d\n", passed, skipped, failed);
    return (failed == 0 && passed > 0) ? 0 : 1;
}
