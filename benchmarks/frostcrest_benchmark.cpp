#include "matrix/core/clock.hpp"
#include "matrix/frostcrest/frost_manager.hpp"
#include "matrix/jobs/job_system.hpp"
#include "matrix/renderer3d/camera3d.hpp"

#include <cstdio>

int main() {
    Matrix::FrostCrest::FrostManager mgr(256u, 32768u);
    Matrix::Camera3D cam;
    cam.position = {0.0f, 4.0f, -8.0f};
    cam.setViewport(1920, 1080);

    auto spawnBurst = [&]() {
        mgr.stopAll();
        for (int i = 0; i < 120; ++i) {
            const float x = static_cast<float>((i % 12) - 6) * 2.5f;
            const float z = static_cast<float>(i / 12) * 2.5f;
            (void)mgr.playPreset(Matrix::FrostCrest::FrostPreset::FrostNova, {x, 0.5f, z});
        }
        mgr.update(0.016f, cam.position);
    };

    spawnBurst();
    Matrix::Clock seqClk;
    for (int f = 0; f < 30; ++f) {
        mgr.update(0.016f, cam.position);
        mgr.buildBatches(cam);
    }
    const double seqMs = (seqClk.elapsedSeconds() * 1000.0) / 30.0;

    spawnBurst();
    Matrix::Jobs::JobSystem jobs;
    jobs.initialize(4u);
    Matrix::Clock parClk;
    for (int f = 0; f < 30; ++f) {
        mgr.updateParallel(0.016f, jobs, cam.position);
        mgr.buildBatches(cam);
    }
    const double parMs = (parClk.elapsedSeconds() * 1000.0) / 30.0;
    jobs.shutdown();

    std::printf("FrostCrest Benchmark | activeParticles=%u | seqUpdate+Batch=%.3f ms/frame | parallelUpdate+Batch=%.3f ms/frame | alphaVerts=%zu | addVerts=%zu\n",
                mgr.stats().activeParticles, seqMs, parMs,
                mgr.alphaVertices().size(), mgr.additiveVertices().size());
    return 0;
}
