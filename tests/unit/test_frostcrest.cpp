#include "test_harness.hpp"

#include "matrix/frostcrest/frost_effect.hpp"
#include "matrix/frostcrest/frost_manager.hpp"
#include "matrix/frostcrest/frost_math.hpp"
#include "matrix/jobs/job_system.hpp"
#include "matrix/renderer/rhi_device.hpp"

#include <cmath>
#include <vector>

MATRIX_TEST(frost_math_curl_noise_and_curves) {
    Matrix::FrostCrest::LightCurlNoise3D curlA(77u, 0.5f);
    Matrix::FrostCrest::LightCurlNoise3D curlB(77u, 0.5f);

    const Matrix::Vec3 s1 = curlA.sample({1.25f, 3.4f, -2.1f});
    const Matrix::Vec3 s2 = curlB.sample({1.25f, 3.4f, -2.1f});
    MATRIX_EXPECT_TRUE(std::abs(s1.x - s2.x) < 1e-5f);
    MATRIX_EXPECT_TRUE(std::abs(s1.y - s2.y) < 1e-5f);
    MATRIX_EXPECT_TRUE(std::abs(s1.z - s2.z) < 1e-5f);

    const Matrix::Vec3 s3 = curlA.sample({5.7f, -1.8f, 4.9f});
    MATRIX_EXPECT_TRUE(Matrix::Vec3::distance(s1, s3) > 1e-3f);

    const float eOut = Matrix::FrostCrest::evaluateEasing(Matrix::FrostCrest::EasingKind::EaseOutQuad, 0.5f);
    MATRIX_EXPECT_TRUE(std::abs(eOut - 0.75f) < 1e-4f);

    Matrix::FrostCrest::FCurve4 curve;
    curve.values = {0.0f, 1.0f, 0.5f, 0.0f};
    curve.times  = {0.0f, 0.25f, 0.75f, 1.0f};
    MATRIX_EXPECT_TRUE(std::abs(curve.evaluate(0.5f) - 0.75f) < 1e-4f);
}

MATRIX_TEST(frost_effect_presets_and_json_roundtrip) {
    for (int i = 0; i <= static_cast<int>(Matrix::FrostCrest::FrostPreset::FrostNova); ++i) {
        const auto preset = static_cast<Matrix::FrostCrest::FrostPreset>(i);
        const auto fx = Matrix::FrostCrest::EffectAsset::makePreset(preset, Matrix::Color::cyan());
        MATRIX_EXPECT_TRUE(!fx.nodes.empty());
        const std::string json = fx.toJson();
        Matrix::FrostCrest::EffectAsset parsed;
        MATRIX_EXPECT_TRUE(Matrix::FrostCrest::EffectAsset::fromJson(json, parsed));
        MATRIX_EXPECT_EQ(parsed.name, fx.name);
        MATRIX_EXPECT_EQ(parsed.nodes.size(), fx.nodes.size());
    }
}

MATRIX_TEST(frost_soa_pool_forces_ribbons_triggers_culling_and_parallel) {
    Matrix::FrostCrest::FrostManager mgr(64u, 8192u);

    // Custom hierarchical effect: OnDeath sub-emitter burst + ground collision bounce + ribbon trail
    Matrix::FrostCrest::EffectAsset fx;
    fx.name = "TriggerBounceChain";
    fx.defaultBoundingRadius = 5.0f;

    Matrix::FrostCrest::EffectNodeDesc parentNode;
    parentNode.name = "Carrier";
    parentNode.kind = Matrix::FrostCrest::EffectNodeKind::Ribbon;
    parentNode.spawnRate = 30.0f;
    parentNode.burstCount = 4u;
    parentNode.emitterDurationSec = 0.2f;
    parentNode.lifetimeSec = {0.12f, 0.15f};
    parentNode.initialVelocity = {{0.0f, -2.0f, 0.0f}, {0.0f, -2.0f, 0.0f}};
    parentNode.collision.enabled = true;
    parentNode.collision.groundHeight = 0.0f;
    parentNode.collision.bounce = 0.8f;
    parentNode.triggers.spawnOnDeathNode = 1;
    parentNode.triggers.burstCount = 3u;

    Matrix::FrostCrest::EffectNodeDesc childNode;
    childNode.name = "DeathSparks";
    childNode.parentIndex = 0;
    childNode.kind = Matrix::FrostCrest::EffectNodeKind::Sprite;
    childNode.spawnRate = 0.0f;
    childNode.burstCount = 0u;
    childNode.emitterDelaySec = 999.0f; // triggered only on death
    childNode.lifetimeSec = {0.4f, 0.5f};
    childNode.forceFields.push_back({Matrix::FrostCrest::ForceFieldKind::Vortex, {0, 1, 0}, 4.0f});

    fx.nodes.push_back(parentNode);
    fx.nodes.push_back(childNode);

    const auto h1 = mgr.play(fx, {0.0f, 0.25f, 0.0f});
    MATRIX_EXPECT_TRUE(mgr.exists(h1));

    // Step enough time for carrier particles to bounce, die, and trigger OnDeath bursts
    for (int s = 0; s < 16; ++s) {
        mgr.update(0.02f, {0.0f, 1.5f, -6.0f});
    }
    MATRIX_EXPECT_TRUE(mgr.stats().spawnedTotal >= 8u);
    MATRIX_EXPECT_TRUE(mgr.stats().activeParticles > 0u);

    // Parallel JobSystem update verification across >1500 particles
    const auto hNova = mgr.playPreset(Matrix::FrostCrest::FrostPreset::FrostNova, {0.0f, 0.5f, 4.0f}, Matrix::Color::cyan(), 1.5f);
    for (int k = 0; k < 35; ++k) {
        (void)mgr.playPreset(Matrix::FrostCrest::FrostPreset::FrostNova, {static_cast<float>(k % 5), 0.5f, 4.0f});
    }
    mgr.update(0.016f, {0.0f, 1.5f, -6.0f});
    MATRIX_EXPECT_TRUE(mgr.stats().activeParticles >= 1200u);

    Matrix::Jobs::JobSystem jobs;
    jobs.initialize(2u);
    mgr.updateParallel(0.016f, jobs, {0.0f, 1.5f, -6.0f});
    jobs.shutdown();
    MATRIX_EXPECT_TRUE(mgr.exists(hNova));

    // Verify frustum culling skips emitters placed behind camera
    Matrix::Camera3D cam;
    cam.position = {0.0f, 1.7f, -6.0f};
    cam.yawRadians = 0.0f;
    cam.pitchRadians = 0.0f;
    cam.setViewport(1280, 720);

    mgr.stopAll();
    (void)mgr.playPreset(Matrix::FrostCrest::FrostPreset::SmokePlume, {0.0f, 1.0f, -60.0f}); // far behind camera
    mgr.update(0.016f, cam.position);
    mgr.buildBatches(cam);
    MATRIX_EXPECT_EQ(mgr.stats().culledEffects, std::uint32_t{1});
    MATRIX_EXPECT_EQ(mgr.alphaVertices().size(), std::size_t{0});
}

#if defined(_WIN32)
MATRIX_TEST(frost_d3d12_batched_gpu_render_smoke) {
    Matrix::RHI::DeviceDesc desc;
    desc.backend = Matrix::RHI::BackendKind::Direct3D12;
    desc.nativeWindowHandle = nullptr;
    desc.width = 640;
    desc.height = 360;
    auto dev = Matrix::RHI::createRHIDevice(desc).value();

    Matrix::FrostCrest::FrostRenderer frostRend(*dev);
    MATRIX_EXPECT_TRUE(frostRend.initialize().isOk());

    Matrix::FrostCrest::FrostManager mgr(64u, 4096u);
    (void)mgr.playPreset(Matrix::FrostCrest::FrostPreset::FrostNova, {0.0f, 1.0f, 5.0f}, Matrix::Color::cyan(), 1.4f);
    (void)mgr.playPreset(Matrix::FrostCrest::FrostPreset::SmokePlume, {-1.5f, 1.0f, 5.0f}, Matrix::Color::white(), 1.0f);
    mgr.update(0.05f, {0.0f, 1.5f, -2.0f});

    Matrix::Camera3D cam;
    cam.position = {0.0f, 1.5f, -2.0f};
    cam.yawRadians = 0.0f;
    cam.pitchRadians = 0.0f;
    cam.setViewport(640, 360);

    MATRIX_EXPECT_TRUE(dev->beginFrame().isOk());
    Matrix::RHI::RenderPassDesc clr;
    clr.clear = true;
    clr.enableDepth = true;
    clr.clearDepth = true;
    MATRIX_EXPECT_TRUE(dev->beginRenderPass(clr).isOk());
    dev->endRenderPass();

    MATRIX_EXPECT_TRUE(mgr.render(frostRend, cam).isOk());
    MATRIX_EXPECT_TRUE(dev->endFrame().isOk());

    // Entire multi-effect scene (AlphaBlend + AdditiveBlend) draws in <= 2 GPU draw calls!
    MATRIX_EXPECT_TRUE(mgr.stats().drawCalls >= 1u && mgr.stats().drawCalls <= 2u);
    MATRIX_EXPECT_TRUE(mgr.stats().verticesSubmitted > 50u);

    std::vector<std::uint8_t> rgba;
    std::uint32_t rw = 0, rh = 0;
    MATRIX_EXPECT_TRUE(dev->readbackBackbuffer(rgba, rw, rh).isOk());
    bool hasBright = false;
    for (std::size_t i = 0; i + 2 < rgba.size(); i += 4u) {
        if (rgba[i + 1u] > 40u || rgba[i + 2u] > 40u) {
            hasBright = true;
            break;
        }
    }
    MATRIX_EXPECT_TRUE(hasBright);
    frostRend.shutdown();
}
#endif

int main() {
    return MatrixTest::runAll("matrix_unit_frostcrest");
}
