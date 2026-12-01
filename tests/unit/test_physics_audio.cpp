#include "test_harness.hpp"

#include "matrix/audio/audio.hpp"
#include "matrix/physics2d/physics2d.hpp"

#include <cmath>
#include <vector>

MATRIX_TEST(physics2d_gravity_collision_raycast_and_triggers) {
    auto phys = Matrix::Physics2D::createPhysicsWorld2D();

    Matrix::Physics2D::RigidBodyDesc floorDesc;
    floorDesc.type = Matrix::Physics2D::BodyType::Static;
    floorDesc.position = {0.0f, 100.0f};
    Matrix::Physics2D::ColliderShape2D floorShape;
    floorShape.type = Matrix::Physics2D::ShapeType::Box;
    floorShape.halfExtents = {200.0f, 20.0f};
    floorDesc.shapes.push_back(floorShape);
    auto floorBody = phys->createBody(floorDesc);

    Matrix::Physics2D::RigidBodyDesc ballDesc;
    ballDesc.type = Matrix::Physics2D::BodyType::Dynamic;
    ballDesc.position = {0.0f, 0.0f};
    Matrix::Physics2D::ColliderShape2D ballShape;
    ballShape.type = Matrix::Physics2D::ShapeType::Circle;
    ballShape.radius = 16.0f;
    ballShape.material.restitution = 0.5f;
    ballDesc.shapes.push_back(ballShape);
    auto ballBody = phys->createBody(ballDesc);

    bool collisionEntered = false;
    phys->setCollisionEnterCallback([&](const Matrix::Physics2D::ContactEvent& ev) {
        if ((ev.bodyA == floorBody && ev.bodyB == ballBody) ||
            (ev.bodyB == floorBody && ev.bodyA == ballBody)) {
            collisionEntered = true;
        }
    });

    for (int i = 0; i < 60; ++i) {
        phys->step(1.0f / 60.0f);
    }

    MATRIX_EXPECT_TRUE(collisionEntered);
    const auto ballPos = phys->position(ballBody);
    MATRIX_EXPECT_TRUE(ballPos.y < 100.0f && ballPos.y > 40.0f);

    const auto hit = phys->raycast({0.0f, -50.0f}, {0.0f, 1.0f}, 300.0f);
    MATRIX_EXPECT_TRUE(hit.hit);
    MATRIX_EXPECT_EQ(hit.body.id, ballBody.id);

    const auto overlaps = phys->overlapBox({0.0f, 100.0f}, {50.0f, 30.0f});
    MATRIX_EXPECT_TRUE(!overlaps.empty());
}

MATRIX_TEST(audio_lockfree_mixer_tones_and_spatial_pan) {
    Matrix::Audio::AudioEngine audio;
    MATRIX_EXPECT_TRUE(audio.initialize(true).isOk());

    const auto tone = audio.createTone(440.0f, 0.25f, 0.5f, false);
    MATRIX_EXPECT_TRUE(tone.isValid());

    Matrix::Audio::PlayParams params;
    params.bus = Matrix::Audio::AudioBus::SFX;
    params.spatial = true;
    params.position = {-200.0f, 0.0f}; // To the left of listener
    params.maxDistance = 400.0f;
    auto voice = audio.play(tone, params);
    MATRIX_EXPECT_TRUE(voice.isValid());

    std::vector<float> stereo(512 * 2, 0.0f);
    audio.mixStereoFrames(stereo.data(), 512);

    float energyL = 0.0f;
    float energyR = 0.0f;
    for (std::size_t i = 0; i < 512; ++i) {
        energyL += std::abs(stereo[i * 2]);
        energyR += std::abs(stereo[i * 2 + 1]);
    }
    MATRIX_EXPECT_TRUE(energyL > energyR);
    MATRIX_EXPECT_TRUE(audio.stats().framesMixed == 512);

    audio.stopVoice(voice);
    audio.mixStereoFrames(stereo.data(), 64);
    MATRIX_EXPECT_EQ(audio.stats().activeVoices, std::uint32_t{0});
    audio.shutdown();
}

MATRIX_TEST(physics_rotated_sat_and_exit_callback_generation) {
    Matrix::Physics2D::PhysicsSettings settings;
    settings.gravity = {0.0f, 500.0f};
    auto phys = Matrix::Physics2D::createPhysicsWorld2D(settings);

    bool sawEnter = false;
    bool sawExit = false;
    phys->setCollisionEnterCallback([&](const Matrix::Physics2D::ContactEvent&) { sawEnter = true; });
    phys->setCollisionExitCallback([&](const Matrix::Physics2D::ContactEvent& ev) {
        if (ev.bodyA.generation >= 1u && ev.bodyB.generation >= 1u) {
            sawExit = true;
        }
    });

    Matrix::Physics2D::RigidBodyDesc rampDesc;
    rampDesc.type = Matrix::Physics2D::BodyType::Static;
    rampDesc.position = {0.0f, 100.0f};
    rampDesc.rotationRadians = 0.25f;
    Matrix::Physics2D::ColliderShape2D rampShape;
    rampShape.type = Matrix::Physics2D::ShapeType::Box;
    rampShape.halfExtents = {140.0f, 16.0f};
    rampDesc.shapes.push_back(rampShape);
    (void)phys->createBody(rampDesc);

    Matrix::Physics2D::RigidBodyDesc boxDesc;
    boxDesc.type = Matrix::Physics2D::BodyType::Dynamic;
    boxDesc.position = {0.0f, 40.0f};
    Matrix::Physics2D::ColliderShape2D boxShape;
    boxShape.type = Matrix::Physics2D::ShapeType::Box;
    boxShape.halfExtents = {18.0f, 18.0f};
    boxShape.material.friction = 0.1f;
    boxDesc.shapes.push_back(boxShape);
    const auto dyn = phys->createBody(boxDesc);

    for (int i = 0; i < 60; ++i) {
        phys->step(1.0f / 60.0f);
    }
    MATRIX_EXPECT_TRUE(sawEnter);
    // Destroy body and step once to verify generation-accurate collision exit fires safely
    phys->destroyBody(dyn);
    phys->step(1.0f / 60.0f);
    MATRIX_EXPECT_TRUE(sawExit);
}

MATRIX_TEST(physics_rotated_poly_circle_raycast_and_friction_torque) {
    auto phys = Matrix::Physics2D::createPhysicsWorld2D({{0.0f, 0.0f}, 6, 2, 0.1f});

    // Diamond convex polygon rotated 45 deg conceptually: corners at (+-30, 0), (0, +-30).
    // Its world AABB covers [-30, 30]^2, so a small circle near (-25, -25) overlaps the AABB
    // but must NOT collide with the diamond edges.
    Matrix::Physics2D::RigidBodyDesc polyDesc;
    polyDesc.type = Matrix::Physics2D::BodyType::Static;
    polyDesc.position = {0.0f, 0.0f};
    Matrix::Physics2D::ColliderShape2D polyShape;
    polyShape.type = Matrix::Physics2D::ShapeType::Polygon;
    polyShape.polygonVertexCount = 4;
    polyShape.polygonVertices[0] = {0.0f, -30.0f};
    polyShape.polygonVertices[1] = {30.0f, 0.0f};
    polyShape.polygonVertices[2] = {0.0f, 30.0f};
    polyShape.polygonVertices[3] = {-30.0f, 0.0f};
    polyDesc.shapes.push_back(polyShape);
    const auto polyBody = phys->createBody(polyDesc);

    Matrix::Physics2D::RigidBodyDesc missCircleDesc;
    missCircleDesc.type = Matrix::Physics2D::BodyType::Dynamic;
    missCircleDesc.position = {-26.0f, -26.0f};
    Matrix::Physics2D::ColliderShape2D cShape;
    cShape.type = Matrix::Physics2D::ShapeType::Circle;
    cShape.radius = 4.0f;
    missCircleDesc.shapes.push_back(cShape);
    const auto missCircle = phys->createBody(missCircleDesc);

    bool falseHit = false;
    phys->setCollisionEnterCallback([&](const Matrix::Physics2D::ContactEvent&) { falseHit = true; });
    phys->step(1.0f / 60.0f);
    MATRIX_EXPECT_TRUE(!falseHit);
    MATRIX_EXPECT_TRUE(std::abs(phys->position(missCircle).x - (-26.0f)) < 1e-3f);

    // Ray through empty corner region y=-26, x>=10 (inside [-30,30]^2 AABB, outside diamond) must miss.
    const auto missRay = phys->raycast({10.0f, -26.0f}, {1.0f, 0.0f}, 50.0f);
    MATRIX_EXPECT_TRUE(!missRay.hit);
    const auto hitRay = phys->raycast({0.0f, -50.0f}, {0.0f, 1.0f}, 100.0f);
    MATRIX_EXPECT_TRUE(hitRay.hit);
    MATRIX_EXPECT_EQ(hitRay.body.id, polyBody.id);

    // Rotated box + friction torque check
    auto spinPhys = Matrix::Physics2D::createPhysicsWorld2D({{0.0f, 500.0f}, 6, 2, 0.0f});
    Matrix::Physics2D::RigidBodyDesc floorDesc;
    floorDesc.type = Matrix::Physics2D::BodyType::Static;
    floorDesc.position = {0.0f, 40.0f};
    Matrix::Physics2D::ColliderShape2D fShape;
    fShape.type = Matrix::Physics2D::ShapeType::Box;
    fShape.halfExtents = {200.0f, 10.0f};
    fShape.material.friction = 0.9f;
    floorDesc.shapes.push_back(fShape);
    (void)spinPhys->createBody(floorDesc);

    Matrix::Physics2D::RigidBodyDesc slideBoxDesc;
    slideBoxDesc.type = Matrix::Physics2D::BodyType::Dynamic;
    slideBoxDesc.position = {0.0f, 18.0f};
    slideBoxDesc.linearVelocity = {200.0f, 50.0f};
    Matrix::Physics2D::ColliderShape2D bShape;
    bShape.type = Matrix::Physics2D::ShapeType::Box;
    bShape.halfExtents = {12.0f, 12.0f};
    bShape.material.friction = 0.9f;
    slideBoxDesc.shapes.push_back(bShape);
    const auto spinner = spinPhys->createBody(slideBoxDesc);

    for (int i = 0; i < 10; ++i) {
        spinPhys->step(1.0f / 60.0f);
    }
    MATRIX_EXPECT_TRUE(std::abs(spinPhys->rotation(spinner)) > 1e-3f);
}

int main() {
    return MatrixTest::runAll("matrix_unit_physics_audio");
}
