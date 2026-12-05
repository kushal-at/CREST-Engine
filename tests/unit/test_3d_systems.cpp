#include "test_harness.hpp"

#include "matrix/audio/audio.hpp"
#include "matrix/core/asset_pack.hpp"
#include "matrix/ecs/components.hpp"
#include "matrix/math/math3d.hpp"
#include "matrix/physics3d/physics3d.hpp"
#include "matrix/renderer/rhi_device.hpp"
#include "matrix/renderer3d/camera3d.hpp"
#include "matrix/renderer3d/mesh.hpp"
#include "matrix/renderer3d/renderer3d.hpp"
#include "matrix/renderer3d/skeleton3d.hpp"
#include "matrix/scene/scene.hpp"

#include <cmath>
#include <cstring>
#include <string>
#include <vector>

MATRIX_TEST(math3d_quat_matrix_frustum_roundtrip) {
    const Matrix::Vec3 up{0.0f, 1.0f, 0.0f};
    const Matrix::Quat q90 = Matrix::Quat::fromAxisAngle(up, 1.5707963f);
    const Matrix::Vec3 rotated = q90.rotate({0.0f, 0.0f, 1.0f});
    MATRIX_EXPECT_TRUE(std::abs(rotated.x - 1.0f) < 1e-4f);
    MATRIX_EXPECT_TRUE(std::abs(rotated.y) < 1e-4f);
    MATRIX_EXPECT_TRUE(std::abs(rotated.z) < 1e-4f);

    const Matrix::Quat eulerQ = Matrix::Quat::fromEulerRadians({0.3f, 0.7f, -0.2f});
    const Matrix::Vec3 backEuler = eulerQ.toEulerRadians();
    MATRIX_EXPECT_TRUE(std::abs(backEuler.x - 0.3f) < 1e-3f);
    MATRIX_EXPECT_TRUE(std::abs(backEuler.y - 0.7f) < 1e-3f);
    MATRIX_EXPECT_TRUE(std::abs(backEuler.z - (-0.2f)) < 1e-3f);

    const Matrix::Quat halfQ = Matrix::Quat::slerp(Matrix::Quat::identity(), q90, 0.5f);
    MATRIX_EXPECT_TRUE(std::abs(halfQ.length() - 1.0f) < 1e-5f);

    Matrix::Camera3D cam;
    cam.position = {0.0f, 2.0f, -6.0f};
    cam.yawRadians = 0.0f;
    cam.pitchRadians = 0.0f;
    cam.setViewport(1280, 720);
    const Matrix::Frustum3D frustum = cam.frustum();
    MATRIX_EXPECT_TRUE(frustum.intersectsAabb({{-0.5f, 1.5f, -0.5f}, {0.5f, 2.5f, 0.5f}}));
    MATRIX_EXPECT_TRUE(!frustum.intersectsAabb({{-0.5f, 1.5f, -20.0f}, {0.5f, 2.5f, -15.0f}}));
}

MATRIX_TEST(mesh_builder_primitives_and_obj_parser) {
    const auto cube = Matrix::MeshBuilder::createCube(2.0f);
    MATRIX_EXPECT_EQ(cube.vertices.size(), std::size_t{24});
    MATRIX_EXPECT_EQ(cube.indices.size(), std::size_t{36});
    MATRIX_EXPECT_TRUE(std::abs(cube.bounds.max.x - 1.0f) < 1e-4f);

    const auto plane = Matrix::MeshBuilder::createPlane(10.0f, 10.0f, 2);
    MATRIX_EXPECT_TRUE(!plane.vertices.empty() && !plane.indices.empty());

    const auto sphere = Matrix::MeshBuilder::createSphere(0.5f, 16, 12);
    MATRIX_EXPECT_TRUE(sphere.indices.size() >= 100u);
    MATRIX_EXPECT_TRUE(std::abs(sphere.bounds.max.y - 0.5f) < 1e-3f);

    const auto capsule = Matrix::MeshBuilder::createCapsule(0.4f, 0.5f, 12, 4);
    MATRIX_EXPECT_TRUE(capsule.indices.size() >= 100u);

    const auto cyl = Matrix::MeshBuilder::createCylinder(0.5f, 1.0f, 12);
    MATRIX_EXPECT_TRUE(cyl.indices.size() >= 72u);

    const char* objText =
        "v -1 0 0\n"
        "v 1 0 0\n"
        "v 1 2 0\n"
        "v -1 2 0\n"
        "vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\n"
        "vn 0 0 -1\n"
        "f 1/1/1 2/2/1 3/3/1 4/4/1\n";
    const auto objRes = Matrix::MeshBuilder::loadObjFromMemory(
        reinterpret_cast<const std::uint8_t*>(objText), std::strlen(objText));
    MATRIX_EXPECT_TRUE(objRes.isOk());
    MATRIX_EXPECT_EQ(objRes.value().indices.size(), std::size_t{6});

    const char* badObj = "v 1 0 0\nf 99 100 101\n";
    const auto badRes = Matrix::MeshBuilder::loadObjFromMemory(
        reinterpret_cast<const std::uint8_t*>(badObj), std::strlen(badObj));
    MATRIX_EXPECT_TRUE(badRes.isErr());

    // Verify downloaded CC0 Kenney GLB loads cleanly if available
    if (Matrix::AssetVFS::exists("C:/games/tes1/assets/nature/tree_oak.glb")) {
        const auto glbRes = Matrix::MeshBuilder::loadGlbFile("C:/games/tes1/assets/nature/tree_oak.glb");
        MATRIX_EXPECT_TRUE(glbRes.isOk());
        MATRIX_EXPECT_TRUE(glbRes.value().size() == 2u);
    }
    if (Matrix::AssetVFS::exists("C:/games/tes1/assets/character/character-a.glb")) {
        const auto charRes = Matrix::MeshBuilder::loadGlbFile("C:/games/tes1/assets/character/character-a.glb");
        MATRIX_EXPECT_TRUE(charRes.isOk());
        MATRIX_EXPECT_TRUE(charRes.value().size() >= 6u);
    }
}

MATRIX_TEST(renderer3d_null_rhi_frustum_cull_and_shadows) {
    Matrix::RHI::DeviceDesc desc;
    desc.backend = Matrix::RHI::BackendKind::Null;
    desc.width = 320;
    desc.height = 180;
    auto dev = Matrix::RHI::createRHIDevice(desc).value();

    Matrix::Renderer3D r3d(*dev);
    MATRIX_EXPECT_TRUE(r3d.initialize().isOk());

    Matrix::Camera3D cam;
    cam.position = {0.0f, 2.0f, -6.0f};
    cam.yawRadians = 0.0f;
    cam.pitchRadians = 0.0f;
    cam.setViewport(320, 180);

    r3d.clearPointLights();
    r3d.addPointLight(Matrix::PointLight3D{{2.0f, 2.5f, 0.0f}, Matrix::Color::amber(), 5.0f, 10.0f});

    r3d.beginScene(cam);
    Matrix::MeshDrawDesc visibleMesh;
    visibleMesh.mesh = r3d.cubeMesh();
    visibleMesh.model = Matrix::Math3D::translation({0.0f, 0.0f, 0.0f});
    visibleMesh.material.albedoColor = Matrix::Color::red();
    r3d.submitMesh(visibleMesh);

    Matrix::MeshDrawDesc behindCamera;
    behindCamera.mesh = r3d.sphereMesh();
    behindCamera.model = Matrix::Math3D::translation({0.0f, 0.0f, -25.0f});
    r3d.submitMesh(behindCamera);

    r3d.drawWireBox3D({0.0f, 0.0f, 0.0f}, {0.6f, 0.6f, 0.6f}, Matrix::Quat::identity(), Matrix::Color::green());
    MATRIX_EXPECT_TRUE(r3d.endScene().isOk());

    MATRIX_EXPECT_EQ(r3d.stats().meshesSubmitted, std::uint64_t{2});
    MATRIX_EXPECT_EQ(r3d.stats().meshesCulled, std::uint64_t{1});
    MATRIX_EXPECT_TRUE(r3d.stats().shadowDrawCalls >= 1u);
    MATRIX_EXPECT_TRUE(r3d.stats().drawCalls >= 2u);
    r3d.shutdown();
}

#if defined(_WIN32)
MATRIX_TEST(renderer3d_d3d12_offscreen_pbr_and_shadow_render) {
    Matrix::RHI::DeviceDesc desc;
    desc.backend = Matrix::RHI::BackendKind::Direct3D12;
    desc.nativeWindowHandle = nullptr;
    desc.width = 256;
    desc.height = 144;
    auto devRes = Matrix::RHI::createRHIDevice(desc);
    MATRIX_EXPECT_TRUE(devRes.isOk());
    auto dev = std::move(devRes).value();

    Matrix::Renderer3D r3d(*dev);
    MATRIX_EXPECT_TRUE(r3d.initialize().isOk());

    Matrix::Camera3D cam;
    cam.position = {0.0f, 2.5f, -5.0f};
    cam.yawRadians = 0.0f;
    cam.pitchRadians = 0.35f;
    cam.setViewport(256, 144);

    r3d.clearPointLights();
    r3d.addPointLight({{-1.5f, 2.0f, -1.0f}, Matrix::Color::fromRgba8(90, 170, 255), 8.0f, 12.0f});
    r3d.beginScene(cam);

    Matrix::MeshDrawDesc floorDraw;
    floorDraw.mesh = r3d.planeMesh();
    floorDraw.model = Matrix::Math3D::scale({2.0f, 1.0f, 2.0f});
    floorDraw.material.roughness = 0.8f;
    r3d.submitMesh(floorDraw);

    Matrix::MeshDrawDesc sphereDraw;
    sphereDraw.mesh = r3d.sphereMesh();
    sphereDraw.model = Matrix::Math3D::translation({0.0f, 1.0f, 0.0f}) * Matrix::Math3D::scale({1.6f, 1.6f, 1.6f});
    sphereDraw.material.albedoColor = Matrix::Color::fromRgba8(220, 80, 50);
    sphereDraw.material.metallic = 0.7f;
    sphereDraw.material.roughness = 0.25f;
    r3d.submitMesh(sphereDraw);

    r3d.drawWireSphere3D({0.0f, 1.0f, 0.0f}, 1.0f, Matrix::Color::green());
    MATRIX_EXPECT_TRUE(r3d.endScene().isOk());

    std::vector<std::uint8_t> rgba;
    std::uint32_t rw = 0;
    std::uint32_t rh = 0;
    const auto readRes = dev->readbackBackbuffer(rgba, rw, rh);
    MATRIX_EXPECT_TRUE(readRes.isOk());
    MATRIX_EXPECT_EQ(rw, 256u);
    MATRIX_EXPECT_EQ(rh, 144u);
    MATRIX_EXPECT_EQ(rgba.size(), std::size_t{256u * 144u * 4u});

    bool hasVariedPixels = false;
    for (std::size_t i = 4; i < rgba.size(); i += 4) {
        if (rgba[i] != rgba[0] || rgba[i + 1] != rgba[1] || rgba[i + 2] != rgba[2]) {
            hasVariedPixels = true;
            break;
        }
    }
    MATRIX_EXPECT_TRUE(hasVariedPixels);
    r3d.shutdown();
}
#endif

MATRIX_TEST(physics3d_sat_box_sphere_capsule_raycast_and_controller) {
    auto world = Matrix::Physics3D::createPhysicsWorld3D();

    Matrix::Physics3D::RigidBody3DDesc floorDesc;
    floorDesc.type = Matrix::Physics3D::BodyType3D::Static;
    floorDesc.position = {0.0f, -0.5f, 0.0f};
    Matrix::Physics3D::ColliderShape3D floorShape;
    floorShape.type = Matrix::Physics3D::ShapeType3D::Box;
    floorShape.halfExtents = {15.0f, 0.5f, 15.0f};
    floorDesc.shapes.push_back(floorShape);
    const auto floorBody = world->createBody(floorDesc);
    MATRIX_EXPECT_TRUE(world->isBodyValid(floorBody));

    // Dynamic rotated cube resting above floor
    Matrix::Physics3D::RigidBody3DDesc cubeDesc;
    cubeDesc.type = Matrix::Physics3D::BodyType3D::Dynamic;
    cubeDesc.position = {0.0f, 2.0f, 0.0f};
    cubeDesc.rotation = Matrix::Quat::fromEulerRadians({0.1f, 0.4f, 0.1f});
    Matrix::Physics3D::ColliderShape3D cubeShape;
    cubeShape.type = Matrix::Physics3D::ShapeType3D::Box;
    cubeShape.halfExtents = {0.5f, 0.5f, 0.5f};
    cubeDesc.shapes.push_back(cubeShape);
    const auto cubeBody = world->createBody(cubeDesc);

    // Sphere trigger volume at (4, 1, 0)
    int triggerEnters = 0;
    world->setTriggerEnterCallback([&](const Matrix::Physics3D::ContactEvent3D&) {
        ++triggerEnters;
    });

    Matrix::Physics3D::RigidBody3DDesc trigDesc;
    trigDesc.type = Matrix::Physics3D::BodyType3D::Static;
    trigDesc.position = {4.0f, 1.0f, 0.0f};
    Matrix::Physics3D::ColliderShape3D trigShape;
    trigShape.type = Matrix::Physics3D::ShapeType3D::Sphere;
    trigShape.radius = 1.0f;
    trigShape.isTrigger = true;
    trigDesc.shapes.push_back(trigShape);
    (void)world->createBody(trigDesc);

    Matrix::Physics3D::RigidBody3DDesc sphereDesc;
    sphereDesc.type = Matrix::Physics3D::BodyType3D::Dynamic;
    sphereDesc.position = {4.0f, 1.5f, 0.0f};
    Matrix::Physics3D::ColliderShape3D sphereShape;
    sphereShape.type = Matrix::Physics3D::ShapeType3D::Sphere;
    sphereShape.radius = 0.4f;
    sphereDesc.shapes.push_back(sphereShape);
    const auto sphereBody = world->createBody(sphereDesc);

    for (int i = 0; i < 90; ++i) {
        world->step(1.0f / 60.0f);
    }

    const Matrix::Vec3 cubePos = world->position(cubeBody);
    MATRIX_EXPECT_TRUE(cubePos.y > 0.25f && cubePos.y < 1.2f);
    MATRIX_EXPECT_TRUE(triggerEnters >= 1);

    // Raycast downwards onto cube + floor
    const auto hit = world->raycast({0.0f, 5.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, 10.0f);
    MATRIX_EXPECT_TRUE(hit.hit);
    MATRIX_EXPECT_EQ(hit.body.id, cubeBody.id);

    const auto overlaps = world->overlapSphere({4.0f, 1.0f, 0.0f}, 2.0f);
    MATRIX_EXPECT_TRUE(!overlaps.empty());

    // CharacterController3D movement against floor + wall
    Matrix::Physics3D::RigidBody3DDesc wallDesc;
    wallDesc.type = Matrix::Physics3D::BodyType3D::Static;
    wallDesc.position = {-6.0f, 1.5f, 0.0f};
    Matrix::Physics3D::ColliderShape3D wallShape;
    wallShape.type = Matrix::Physics3D::ShapeType3D::Box;
    wallShape.halfExtents = {0.5f, 2.0f, 4.0f};
    wallDesc.shapes.push_back(wallShape);
    (void)world->createBody(wallDesc);

    Matrix::Physics3D::RigidBody3DDesc ccDesc;
    ccDesc.type = Matrix::Physics3D::BodyType3D::Kinematic;
    ccDesc.position = {-4.0f, 0.9f, 0.0f};
    Matrix::Physics3D::ColliderShape3D ccShape;
    ccShape.type = Matrix::Physics3D::ShapeType3D::Capsule;
    ccShape.radius = 0.4f;
    ccShape.halfHeight = 0.5f;
    ccDesc.shapes.push_back(ccShape);
    const auto ccBody = world->createBody(ccDesc);

    Matrix::Physics3D::CharacterController3D controller;
    controller.body = ccBody;
    for (int i = 0; i < 40; ++i) {
        controller.moveAndSlide(*world, {-0.1f, -0.15f, 0.0f}, 1.0f / 60.0f);
    }
    MATRIX_EXPECT_TRUE(controller.isGrounded);
    MATRIX_EXPECT_TRUE(world->position(ccBody).x > -5.5f);
    MATRIX_EXPECT_TRUE(world->isBodyValid(sphereBody));
}

MATRIX_TEST(scene3d_hierarchy_render_and_text_binary_roundtrip) {
    Matrix::Scene scene("Test3DScene");
    const auto root = scene.createEntity("Pivot");
    auto* rootTr = scene.world().tryAdd<Matrix::ECS::Transform3D>(root);
    MATRIX_EXPECT_TRUE(rootTr != nullptr);
    rootTr->position = {5.0f, 1.0f, 0.0f};

    const auto child = scene.createEntity("CubeChild", root);
    auto* childTr = scene.world().tryAdd<Matrix::ECS::Transform3D>(child);
    MATRIX_EXPECT_TRUE(childTr != nullptr);
    childTr->position = {2.0f, 0.5f, 0.0f};

    auto* mesh = scene.world().tryAdd<Matrix::ECS::MeshRenderer3DComponent>(child);
    MATRIX_EXPECT_TRUE(mesh != nullptr);
    mesh->primitive = Matrix::ECS::MeshPrimitive3D::Sphere;
    mesh->albedoColor = Matrix::Color::fromRgba8(50, 200, 120);
    mesh->metallic = 0.4f;
    mesh->roughness = 0.3f;

    auto* light = scene.world().tryAdd<Matrix::ECS::Light3DComponent>(root);
    MATRIX_EXPECT_TRUE(light != nullptr);
    light->type = Matrix::ECS::LightType3D::Point;
    light->intensity = 6.0f;

    auto* rb3 = scene.world().tryAdd<Matrix::Physics3D::RigidBody3DComponent>(child);
    MATRIX_EXPECT_TRUE(rb3 != nullptr);
    rb3->shape = Matrix::Physics3D::ShapeType3D::Sphere;
    rb3->radius = 0.5f;

    MATRIX_EXPECT_TRUE(scene.has3DContent());
    scene.updateTransforms();
    const auto* updatedChildTr = scene.world().tryGet<Matrix::ECS::Transform3D>(child);
    MATRIX_EXPECT_TRUE(updatedChildTr != nullptr);
    MATRIX_EXPECT_TRUE(std::abs(updatedChildTr->worldPosition.x - 7.0f) < 1e-4f);

    // Text roundtrip
    const std::string txt = scene.serializeToText();
    Matrix::Scene loadedTxt;
    MATRIX_EXPECT_TRUE(loadedTxt.deserializeFromText(txt).isOk());
    MATRIX_EXPECT_TRUE(loadedTxt.has3DContent());
    const auto txtChild = loadedTxt.findByName("CubeChild");
    MATRIX_EXPECT_TRUE(!txtChild.isNull());
    const auto* txtMesh = loadedTxt.world().tryGet<Matrix::ECS::MeshRenderer3DComponent>(txtChild);
    MATRIX_EXPECT_TRUE(txtMesh != nullptr && txtMesh->primitive == Matrix::ECS::MeshPrimitive3D::Sphere);

    // Binary v3 roundtrip
    const auto bin = scene.serializeToBinary();
    Matrix::Scene loadedBin;
    MATRIX_EXPECT_TRUE(loadedBin.deserializeFromBinary(bin.data(), bin.size()).isOk());
    MATRIX_EXPECT_TRUE(loadedBin.has3DContent());
    const auto binChild = loadedBin.findByName("CubeChild");
    MATRIX_EXPECT_TRUE(!binChild.isNull());
    const auto* binRb = loadedBin.world().tryGet<Matrix::Physics3D::RigidBody3DComponent>(binChild);
    MATRIX_EXPECT_TRUE(binRb != nullptr && binRb->shape == Matrix::Physics3D::ShapeType3D::Sphere);

    // Render 3D scene through Null RHI
    Matrix::RHI::DeviceDesc devDesc;
    devDesc.backend = Matrix::RHI::BackendKind::Null;
    auto dev = Matrix::RHI::createRHIDevice(devDesc).value();
    Matrix::Renderer3D r3d(*dev);
    MATRIX_EXPECT_TRUE(r3d.initialize().isOk());
    Matrix::Camera3D cam;
    cam.position = {7.0f, 3.0f, -8.0f};
    cam.setViewport(320, 180);
    r3d.beginScene(cam);
    loadedBin.render3D(r3d);
    MATRIX_EXPECT_TRUE(r3d.endScene().isOk());
    MATRIX_EXPECT_TRUE(r3d.stats().meshesSubmitted >= 1u);
    loadedBin.clearCache3D();
    r3d.shutdown();
}

MATRIX_TEST(audio3d_listener_and_azimuthal_panning) {
    Matrix::Audio::AudioEngine audio;
    MATRIX_EXPECT_TRUE(audio.initialize(true).isOk());
    const auto tone = audio.createTone(440.0f, 0.5f, 0.8f);
    audio.setListener3D({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f});

    Matrix::Audio::PlayParams params;
    params.spatial3D = true;
    params.position3D = {10.0f, 0.0f, 0.0f}; // Purely to the right of listener (+X with +Z forward in LH)
    params.maxDistance = 50.0f;
    (void)audio.play(tone, params);

    std::vector<float> stereo(4096 * 2, 0.0f);
    audio.mixStereoFrames(stereo.data(), 4096);

    double energyL = 0.0;
    double energyR = 0.0;
    for (std::size_t i = 0; i < 4096; ++i) {
        energyL += static_cast<double>(stereo[i * 2] * stereo[i * 2]);
        energyR += static_cast<double>(stereo[i * 2 + 1] * stereo[i * 2 + 1]);
    }
    MATRIX_EXPECT_TRUE(energyR > energyL * 2.0);
    audio.shutdown();
}

namespace {

std::vector<std::uint8_t> buildSyntheticRiggedGlb() {
    std::vector<std::uint8_t> bin;
    auto appendBytes = [&](const void* ptr, std::size_t bytes) -> std::size_t {
        while ((bin.size() % 4u) != 0u) bin.push_back(0);
        const std::size_t offset = bin.size();
        const auto* src = static_cast<const std::uint8_t*>(ptr);
        bin.insert(bin.end(), src, src + bytes);
        return offset;
    };

    const float positions[] = {
        -0.35f, 0.0f, 0.0f,
         0.35f, 0.0f, 0.0f,
         0.35f, 2.0f, 0.0f,
        -0.35f, 2.0f, 0.0f,
    };
    const float normals[] = {
        0.0f, 0.0f, -1.0f,
        0.0f, 0.0f, -1.0f,
        0.0f, 0.0f, -1.0f,
        0.0f, 0.0f, -1.0f,
    };
    const std::uint8_t joints[] = {
        0, 0, 0, 0,
        0, 0, 0, 0,
        1, 0, 0, 0,
        1, 0, 0, 0,
    };
    const float weights[] = {
        1.0f, 0.0f, 0.0f, 0.0f,
        1.0f, 0.0f, 0.0f, 0.0f,
        1.0f, 0.0f, 0.0f, 0.0f,
        1.0f, 0.0f, 0.0f, 0.0f,
    };
    const std::uint16_t indices[] = {0, 1, 2, 0, 2, 3};

    // Column-major inverse bind matrices: Root=Identity, UpperArm(at y=1)=Translation(0, -1, 0)
    const float ibms[] = {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f,

        1.0f,  0.0f, 0.0f, 0.0f,
        0.0f,  1.0f, 0.0f, 0.0f,
        0.0f,  0.0f, 1.0f, 0.0f,
        0.0f, -1.0f, 0.0f, 1.0f,
    };
    const float animTimes[] = {0.0f, 1.0f};
    // Quaternion xyzw: identity -> +90 deg rotation around Z axis
    const float animRots[] = {
        0.0f, 0.0f, 0.0f, 1.0f,
        0.0f, 0.0f, 0.70710678f, 0.70710678f,
    };

    const std::size_t offPos = appendBytes(positions, sizeof(positions));
    const std::size_t offNorm = appendBytes(normals, sizeof(normals));
    const std::size_t offJoints = appendBytes(joints, sizeof(joints));
    const std::size_t offWeights = appendBytes(weights, sizeof(weights));
    const std::size_t offIdx = appendBytes(indices, sizeof(indices));
    const std::size_t offIbm = appendBytes(ibms, sizeof(ibms));
    const std::size_t offTimes = appendBytes(animTimes, sizeof(animTimes));
    const std::size_t offRots = appendBytes(animRots, sizeof(animRots));
    while ((bin.size() % 4u) != 0u) bin.push_back(0);

    std::string json = "{";
    json += "\"asset\":{\"version\":\"2.0\"},";
    json += "\"buffers\":[{\"byteLength\":" + std::to_string(bin.size()) + "}],";
    json += "\"bufferViews\":[";
    json += "{\"buffer\":0,\"byteOffset\":" + std::to_string(offPos) + ",\"byteLength\":" + std::to_string(sizeof(positions)) + "},";
    json += "{\"buffer\":0,\"byteOffset\":" + std::to_string(offNorm) + ",\"byteLength\":" + std::to_string(sizeof(normals)) + "},";
    json += "{\"buffer\":0,\"byteOffset\":" + std::to_string(offJoints) + ",\"byteLength\":" + std::to_string(sizeof(joints)) + "},";
    json += "{\"buffer\":0,\"byteOffset\":" + std::to_string(offWeights) + ",\"byteLength\":" + std::to_string(sizeof(weights)) + "},";
    json += "{\"buffer\":0,\"byteOffset\":" + std::to_string(offIdx) + ",\"byteLength\":" + std::to_string(sizeof(indices)) + "},";
    json += "{\"buffer\":0,\"byteOffset\":" + std::to_string(offIbm) + ",\"byteLength\":" + std::to_string(sizeof(ibms)) + "},";
    json += "{\"buffer\":0,\"byteOffset\":" + std::to_string(offTimes) + ",\"byteLength\":" + std::to_string(sizeof(animTimes)) + "},";
    json += "{\"buffer\":0,\"byteOffset\":" + std::to_string(offRots) + ",\"byteLength\":" + std::to_string(sizeof(animRots)) + "}";
    json += "],";
    json += "\"accessors\":[";
    json += "{\"bufferView\":0,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\",\"min\":[-0.35,0,0],\"max\":[0.35,2,0]},";
    json += "{\"bufferView\":1,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\"},";
    json += "{\"bufferView\":2,\"componentType\":5121,\"count\":4,\"type\":\"VEC4\"},";
    json += "{\"bufferView\":3,\"componentType\":5126,\"count\":4,\"type\":\"VEC4\"},";
    json += "{\"bufferView\":4,\"componentType\":5123,\"count\":6,\"type\":\"SCALAR\"},";
    json += "{\"bufferView\":5,\"componentType\":5126,\"count\":2,\"type\":\"MAT4\"},";
    json += "{\"bufferView\":6,\"componentType\":5126,\"count\":2,\"type\":\"SCALAR\"},";
    json += "{\"bufferView\":7,\"componentType\":5126,\"count\":2,\"type\":\"VEC4\"}";
    json += "],";
    json += "\"materials\":[{\"doubleSided\":true,\"pbrMetallicRoughness\":{\"baseColorFactor\":[0.95,0.25,0.15,1.0],\"metallicFactor\":0.1,\"roughnessFactor\":0.6}}],";
    json += "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"JOINTS_0\":2,\"WEIGHTS_0\":3},\"indices\":4,\"material\":0}]}],";
    json += "\"nodes\":[";
    json += "{\"name\":\"Root\",\"children\":[1]},";
    json += "{\"name\":\"UpperArm\",\"translation\":[0.0,1.0,0.0]},";
    json += "{\"name\":\"ArmMesh\",\"mesh\":0,\"skin\":0}";
    json += "],";
    json += "\"skins\":[{\"inverseBindMatrices\":5,\"joints\":[0,1]}],";
    json += "\"animations\":[{\"name\":\"SwingArm\",\"samplers\":[{\"input\":6,\"interpolation\":\"LINEAR\",\"output\":7}],\"channels\":[{\"sampler\":0,\"target\":{\"node\":1,\"path\":\"rotation\"}}]}],";
    json += "\"scenes\":[{\"nodes\":[0,2]}],\"scene\":0";
    json += "}";
    while ((json.size() % 4u) != 0u) json.push_back(' ');

    const std::uint32_t magic = 0x46546C67u;
    const std::uint32_t version = 2u;
    const std::uint32_t jsonLen = static_cast<std::uint32_t>(json.size());
    const std::uint32_t binLen = static_cast<std::uint32_t>(bin.size());
    const std::uint32_t totalLen = 12u + 8u + jsonLen + 8u + binLen;
    const std::uint32_t jsonType = 0x4E4F534Au;
    const std::uint32_t binType = 0x004E4942u;

    std::vector<std::uint8_t> glb(totalLen, 0);
    auto writeU32 = [&](std::size_t off, std::uint32_t v) {
        std::memcpy(glb.data() + off, &v, sizeof(v));
    };
    writeU32(0, magic);
    writeU32(4, version);
    writeU32(8, totalLen);
    writeU32(12, jsonLen);
    writeU32(16, jsonType);
    std::memcpy(glb.data() + 20, json.data(), jsonLen);
    writeU32(20 + jsonLen, binLen);
    writeU32(24 + jsonLen, binType);
    std::memcpy(glb.data() + 28 + jsonLen, bin.data(), binLen);
    return glb;
}

} // namespace

MATRIX_TEST(skeleton3d_glb_rig_animation_and_d3d12_gpu_skinning) {
    const auto glbBytes = buildSyntheticRiggedGlb();
    const auto rigRes = Matrix::MeshBuilder::loadGlbRiggedFromMemory(glbBytes.data(), glbBytes.size());
    MATRIX_EXPECT_TRUE(rigRes.isOk());

    const auto& rig = rigRes.value();
    MATRIX_EXPECT_EQ(rig.submeshes.size(), std::size_t{1});
    MATRIX_EXPECT_TRUE(rig.submeshes[0].isSkinned);
    MATRIX_EXPECT_EQ(rig.submeshes[0].geometry.vertices.size(), std::size_t{4});
    MATRIX_EXPECT_EQ(rig.submeshes[0].geometry.vertices[2].joints[0], std::uint16_t{1});
    MATRIX_EXPECT_TRUE(std::abs(rig.submeshes[0].geometry.vertices[2].weights[0] - 1.0f) < 1e-5f);
    MATRIX_EXPECT_EQ(rig.skeleton.jointCount(), std::size_t{2});
    MATRIX_EXPECT_EQ(rig.skeleton.joints[1].parentIndex, 0);
    MATRIX_EXPECT_EQ(rig.animations.size(), std::size_t{1});

    // Check rest pose skin matrix for UpperArm == Identity
    Matrix::Animator3D animator;
    animator.setSkeleton(&rig.skeleton);
    animator.play(&rig.animations[0], true, 1.0f);
    animator.update(0.0f);
    MATRIX_EXPECT_EQ(animator.skinMatrices().size(), std::size_t{2});
    const Matrix::Vec3 restTip = Matrix::Math3D::transformPoint(animator.skinMatrices()[1], {0.0f, 2.0f, 0.0f});
    MATRIX_EXPECT_TRUE(std::abs(restTip.x - 0.0f) < 1e-3f);
    MATRIX_EXPECT_TRUE(std::abs(restTip.y - 2.0f) < 1e-3f);

    // Advance 1.0s -> UpperArm rotated +90 deg around Z at pivot (0,1,0) -> (0,2,0) swings to (-1,1,0)
    animator.play(&rig.animations[0], false, 1.0f);
    animator.update(1.0f);
    const Matrix::Vec3 swungTip = Matrix::Math3D::transformPoint(animator.skinMatrices()[1], {0.0f, 2.0f, 0.0f});
    MATRIX_EXPECT_TRUE(std::abs(swungTip.x - (-1.0f)) < 1e-3f);
    MATRIX_EXPECT_TRUE(std::abs(swungTip.y - 1.0f) < 1e-3f);

    // Verify Scene::updateAnimations + SkinnedGlb serialization roundtrip
    Matrix::Scene animScene("AnimScene");
    const auto actor = animScene.createEntity("Actor");
    auto* tr3 = animScene.world().tryAdd<Matrix::ECS::Transform3D>(actor);
    MATRIX_EXPECT_TRUE(tr3 != nullptr);
    auto* mr3 = animScene.world().tryAdd<Matrix::ECS::MeshRenderer3DComponent>(actor);
    MATRIX_EXPECT_TRUE(mr3 != nullptr);
    mr3->primitive = Matrix::ECS::MeshPrimitive3D::SkinnedGlb;
    mr3->meshPath = "virtual_rig.glb";
    auto* animComp = animScene.world().tryAdd<Matrix::ECS::Animator3DComponent>(actor);
    MATRIX_EXPECT_TRUE(animComp != nullptr);
    animComp->skeleton = rig.skeleton;
    animComp->clips = rig.animations;
    animComp->loop = false;
    animScene.updateAnimations(0.5f);
    MATRIX_EXPECT_EQ(animComp->skinMatrices.size(), std::size_t{2});

    const auto binData = animScene.serializeToBinary();
    Matrix::Scene roundtripScene;
    MATRIX_EXPECT_TRUE(roundtripScene.deserializeFromBinary(binData.data(), binData.size()).isOk());
    const auto rtActor = roundtripScene.findByName("Actor");
    const auto* rtMr = roundtripScene.world().tryGet<Matrix::ECS::MeshRenderer3DComponent>(rtActor);
    MATRIX_EXPECT_TRUE(rtMr != nullptr && rtMr->primitive == Matrix::ECS::MeshPrimitive3D::SkinnedGlb);

    // Optional real asset check if Kenney character GLB exists
    if (Matrix::AssetVFS::exists("C:/games/tes1/assets/character/character-a.glb")) {
        const auto charRig = Matrix::MeshBuilder::loadGlbRiggedFile("C:/games/tes1/assets/character/character-a.glb");
        MATRIX_EXPECT_TRUE(charRig.isOk());
        MATRIX_EXPECT_TRUE(!charRig.value().submeshes.empty());
    }

#if defined(_WIN32)
    // Verify real Direct3D 12 GPU vertex skinning visually produces a distinct deformed render
    Matrix::RHI::DeviceDesc desc;
    desc.backend = Matrix::RHI::BackendKind::Direct3D12;
    desc.nativeWindowHandle = nullptr;
    desc.width = 160;
    desc.height = 120;
    auto devRes = Matrix::RHI::createRHIDevice(desc);
    MATRIX_EXPECT_TRUE(devRes.isOk());
    auto dev = std::move(devRes).value();

    Matrix::Renderer3D r3d(*dev);
    MATRIX_EXPECT_TRUE(r3d.initialize().isOk());
    auto gpuMeshRes = r3d.createMesh(rig.submeshes[0].geometry);
    MATRIX_EXPECT_TRUE(gpuMeshRes.isOk());
    Matrix::Mesh3D gpuMesh = gpuMeshRes.value();

    Matrix::Camera3D cam;
    cam.position = {0.0f, 1.0f, -4.0f};
    cam.yawRadians = 0.0f;
    cam.pitchRadians = 0.0f;
    cam.setViewport(160, 120);

    auto renderWithPose = [&](const std::vector<Matrix::Mat4>& skinMats, std::vector<std::uint8_t>& outRgba) {
        r3d.beginScene(cam);
        Matrix::MeshDrawDesc draw;
        draw.mesh = gpuMesh;
        draw.model = Matrix::Mat4::identity();
        draw.material.albedoColor = Matrix::Color::fromRgba8(240, 65, 45);
        draw.material.doubleSided = true;
        draw.skinMatrices = skinMats;
        r3d.submitMesh(draw);
        MATRIX_EXPECT_TRUE(r3d.endScene().isOk());
        std::uint32_t rw = 0;
        std::uint32_t rh = 0;
        MATRIX_EXPECT_TRUE(dev->readbackBackbuffer(outRgba, rw, rh).isOk());
        MATRIX_EXPECT_EQ(rw, 160u);
        MATRIX_EXPECT_EQ(rh, 120u);
    };

    Matrix::Animator3D restAnim;
    restAnim.setSkeleton(&rig.skeleton);
    restAnim.play(&rig.animations[0], false, 1.0f);
    restAnim.update(0.0f);
    std::vector<std::uint8_t> restFrame;
    renderWithPose(restAnim.skinMatrices(), restFrame);

    restAnim.update(1.0f);
    std::vector<std::uint8_t> bentFrame;
    renderWithPose(restAnim.skinMatrices(), bentFrame);

    MATRIX_EXPECT_EQ(restFrame.size(), bentFrame.size());
    std::size_t diffPixels = 0;
    for (std::size_t i = 0; i < restFrame.size(); i += 4u) {
        if (std::abs(static_cast<int>(restFrame[i]) - static_cast<int>(bentFrame[i])) > 8 ||
            std::abs(static_cast<int>(restFrame[i + 1]) - static_cast<int>(bentFrame[i + 1])) > 8 ||
            std::abs(static_cast<int>(restFrame[i + 2]) - static_cast<int>(bentFrame[i + 2])) > 8) {
            ++diffPixels;
        }
    }
    MATRIX_EXPECT_TRUE(diffPixels >= 50u);

    r3d.destroyMesh(gpuMesh);
    r3d.shutdown();
#endif
}

MATRIX_TEST(math3d_inverse_ray_sphere_and_camera_projection) {
    Matrix::Vec3 v{1.0f, 2.0f, 3.0f};
    v = v * Matrix::Vec3{2.0f, 3.0f, 4.0f};
    MATRIX_EXPECT_TRUE(std::abs(v.x - 2.0f) < 1e-4f);
    MATRIX_EXPECT_TRUE(std::abs(v.y - 6.0f) < 1e-4f);
    MATRIX_EXPECT_TRUE(std::abs(v.z - 12.0f) < 1e-4f);
    MATRIX_EXPECT_TRUE(std::abs(Matrix::Vec3::distance({0.0f, 0.0f, 0.0f}, {0.0f, 3.0f, 4.0f}) - 5.0f) < 1e-4f);

    const Matrix::Mat4 trs = Matrix::Math3D::trs({3.0f, -2.0f, 7.0f},
                                                 Matrix::Quat::fromEulerRadians({0.3f, 0.7f, -0.2f}),
                                                 {1.5f, 2.0f, 0.75f});
    const Matrix::Mat4 inv = Matrix::Math3D::inverse(trs);
    const Matrix::Mat4 prod = trs * inv;
    MATRIX_EXPECT_TRUE(std::abs(prod.m[0] - 1.0f) < 1e-3f);
    MATRIX_EXPECT_TRUE(std::abs(prod.m[5] - 1.0f) < 1e-3f);
    MATRIX_EXPECT_TRUE(std::abs(prod.m[10] - 1.0f) < 1e-3f);
    MATRIX_EXPECT_TRUE(std::abs(prod.m[15] - 1.0f) < 1e-3f);
    MATRIX_EXPECT_TRUE(std::abs(prod.m[12]) < 1e-3f && std::abs(prod.m[13]) < 1e-3f);

    float hitT = 0.0f;
    MATRIX_EXPECT_TRUE(Matrix::Math3D::intersectRaySphere({0.0f, 0.0f, 5.0f},
                                                          {0.0f, 0.0f, -1.0f},
                                                          {0.0f, 0.0f, 0.0f},
                                                          1.0f,
                                                          20.0f,
                                                          hitT));
    MATRIX_EXPECT_TRUE(std::abs(hitT - 4.0f) < 1e-3f);
    // Point-blank inside sphere should return exit hit
    MATRIX_EXPECT_TRUE(Matrix::Math3D::intersectRaySphere({0.0f, 0.0f, 0.0f},
                                                          {0.0f, 0.0f, -1.0f},
                                                          {0.0f, 0.0f, 0.0f},
                                                          1.0f,
                                                          20.0f,
                                                          hitT));
    MATRIX_EXPECT_TRUE(std::abs(hitT - 1.0f) < 1e-3f);

    Matrix::Camera3D cam;
    cam.position = {0.0f, 1.7f, 6.0f};
    cam.yawRadians = 0.0f;
    cam.pitchRadians = 0.0f;
    cam.setViewport(1280, 720);
    cam.fovDegrees = 60.0f;

    Matrix::Vec2 screenPx{};
    MATRIX_EXPECT_TRUE(cam.worldToScreen({1.5f, 1.7f, 12.0f}, screenPx));
    MATRIX_EXPECT_TRUE(screenPx.x > 640.0f && screenPx.x < 1280.0f);
    MATRIX_EXPECT_TRUE(std::abs(screenPx.y - 360.0f) < 1.0f);

    Matrix::Vec3 rayOrig{};
    Matrix::Vec3 rayDir{};
    cam.screenToWorldRay(screenPx, rayOrig, rayDir);
    MATRIX_EXPECT_TRUE(Matrix::Math3D::intersectRaySphere(rayOrig, rayDir, {1.5f, 1.7f, 12.0f}, 0.1f, 20.0f, hitT));
}

MATRIX_TEST(physics3d_sap_broadphase_sparse_and_recycled_pair_events) {
    auto world = Matrix::Physics3D::createPhysicsWorld3D();

    int enterCount = 0;
    int exitCount = 0;
    world->setCollisionEnterCallback([&](const Matrix::Physics3D::ContactEvent3D&) { ++enterCount; });
    world->setCollisionExitCallback([&](const Matrix::Physics3D::ContactEvent3D&) { ++exitCount; });

    // Create 300 separated static boxes along X to exercise sweep-and-prune early-out
    for (int i = 0; i < 300; ++i) {
        Matrix::Physics3D::RigidBody3DDesc sDesc;
        sDesc.type = Matrix::Physics3D::BodyType3D::Static;
        sDesc.position = {static_cast<float>(i) * 5.0f + 100.0f, 0.0f, 0.0f};
        (void)world->createBody(sDesc);
    }

    // Add two touching spheres near origin and then destroy & recycle slot B immediately
    Matrix::Physics3D::RigidBody3DDesc dynA;
    dynA.type = Matrix::Physics3D::BodyType3D::Dynamic;
    dynA.gravityScale = 0.0f;
    dynA.position = {0.0f, 0.0f, 0.0f};
    dynA.shapes.push_back({Matrix::Physics3D::ShapeType3D::Sphere, {}, {}, 1.0f});
    const auto a = world->createBody(dynA);

    Matrix::Physics3D::RigidBody3DDesc dynB = dynA;
    dynB.position = {1.5f, 0.0f, 0.0f};
    const auto b1 = world->createBody(dynB);

    world->step(1.0f / 60.0f);
    MATRIX_EXPECT_EQ(enterCount, 1);

    // Destroy b1 and immediately allocate b2 reusing b1's slot ID with bumped generation
    world->destroyBody(b1);
    const auto b2 = world->createBody(dynB);
    MATRIX_EXPECT_EQ(b2.id, b1.id);
    MATRIX_EXPECT_TRUE(b2.generation != b1.generation);

    world->step(1.0f / 60.0f);
    // b1 exited and b2 entered as distinct generational pair
    MATRIX_EXPECT_EQ(exitCount, 1);
    MATRIX_EXPECT_EQ(enterCount, 2);
    MATRIX_EXPECT_TRUE(world->isBodyValid(a) && world->isBodyValid(b2));
}

MATRIX_TEST(physics3d_wide_floor_contact_no_false_torque_and_callback_safety) {
    auto world = Matrix::Physics3D::createPhysicsWorld3D({{0.0f, -9.81f, 0.0f}, 8, 2, 0.05f});

    Matrix::Physics3D::RigidBody3DDesc floorDesc;
    floorDesc.type = Matrix::Physics3D::BodyType3D::Static;
    floorDesc.position = {0.0f, 0.0f, 0.0f};
    floorDesc.shapes.push_back({Matrix::Physics3D::ShapeType3D::Box, {}, {100.0f, 0.5f, 100.0f}});
    (void)world->createBody(floorDesc);

    // Drop a small cube far from floor origin; contact point must be near (40, 0.5, -25), not midpoint (20, 0.5, -12.5).
    Matrix::Physics3D::RigidBody3DDesc cubeDesc;
    cubeDesc.type = Matrix::Physics3D::BodyType3D::Dynamic;
    cubeDesc.position = {40.0f, 1.05f, -25.0f};
    Matrix::Physics3D::ColliderShape3D cubeShape;
    cubeShape.type = Matrix::Physics3D::ShapeType3D::Box;
    cubeShape.halfExtents = {0.5f, 0.5f, 0.5f};
    cubeShape.material.restitution = 0.0f;
    cubeDesc.shapes.push_back(cubeShape);
    const auto cube = world->createBody(cubeDesc);

    Matrix::Vec3 contactPt{};
    bool sawEnter = false;
    world->setCollisionEnterCallback([&](const Matrix::Physics3D::ContactEvent3D& ev) {
        if (!sawEnter) {
            sawEnter = true;
            contactPt = ev.point;
            for (int k = 0; k < 64; ++k) {
                Matrix::Physics3D::RigidBody3DDesc extra;
                extra.type = Matrix::Physics3D::BodyType3D::Static;
                extra.position = {500.0f + static_cast<float>(k) * 5.0f, 0.0f, 0.0f};
                (void)world->createBody(extra);
            }
        }
    });

    for (int i = 0; i < 20; ++i) {
        world->step(1.0f / 60.0f);
    }
    MATRIX_EXPECT_TRUE(sawEnter);
    MATRIX_EXPECT_TRUE(std::abs(contactPt.x - 40.0f) < 1.0f);
    MATRIX_EXPECT_TRUE(std::abs(contactPt.z - (-25.0f)) < 1.0f);
    const auto rotAngles = world->rotation(cube).toEulerRadians();
    MATRIX_EXPECT_TRUE(rotAngles.length() < 0.05f);
}

MATRIX_TEST(obj_vertex_dedup_and_glb_parser_hardening) {
    // Shared quad vertices in OBJ must be deduplicated into 4 vertices + 6 indices
    const char* objSrc =
        "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\n"
        "vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\n"
        "vn 0 0 1\n"
        "f 1/1/1 2/2/1 3/3/1\n"
        "f 1/1/1 3/3/1 4/4/1\n";
    const auto objRes = Matrix::MeshBuilder::loadObjFromMemory(
        reinterpret_cast<const std::uint8_t*>(objSrc), std::strlen(objSrc));
    MATRIX_EXPECT_TRUE(objRes.isOk());
    MATRIX_EXPECT_EQ(objRes.value().vertices.size(), std::size_t{4});
    MATRIX_EXPECT_EQ(objRes.value().indices.size(), std::size_t{6});

    auto makeGlb = [](const std::string& jsonStr, const std::vector<std::uint8_t>& bin) {
        std::string paddedJson = jsonStr;
        while ((paddedJson.size() & 3u) != 0u) paddedJson.push_back(' ');
        std::vector<std::uint8_t> binPadded = bin;
        while ((binPadded.size() & 3u) != 0u) binPadded.push_back(0u);
        std::vector<std::uint8_t> out;
        auto pushU32 = [&](std::uint32_t v) {
            out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
            out.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
            out.push_back(static_cast<std::uint8_t>((v >> 16u) & 0xFFu));
            out.push_back(static_cast<std::uint8_t>((v >> 24u) & 0xFFu));
        };
        const std::uint32_t totalLen = static_cast<std::uint32_t>(
            12u + 8u + paddedJson.size() + 8u + binPadded.size());
        pushU32(0x46546C67u);
        pushU32(2u);
        pushU32(totalLen);
        pushU32(static_cast<std::uint32_t>(paddedJson.size()));
        pushU32(0x4E4F534Au);
        out.insert(out.end(), paddedJson.begin(), paddedJson.end());
        pushU32(static_cast<std::uint32_t>(binPadded.size()));
        pushU32(0x004E4942u);
        out.insert(out.end(), binPadded.begin(), binPadded.end());
        return out;
    };

    const std::vector<std::uint8_t> dummyBin(64u, 0u);
    // 1. Negative byteStride must be rejected cleanly
    const auto negStrideGlb = makeGlb(
        R"({"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36,"byteStride":-4}],)"
        R"("meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}]})",
        dummyBin);
    MATRIX_EXPECT_TRUE(!Matrix::MeshBuilder::loadGlbFromMemory(negStrideGlb.data(), negStrideGlb.size()).isOk());

    // 2. Diamond DAG of depth 32 must finish instantaneously in O(V), never hang O(2^32)
    std::string dagNodes = R"("nodes":[)";
    for (int i = 0; i < 32; ++i) {
        if (i > 0) dagNodes += ",";
        if (i + 1 < 32) {
            dagNodes += "{\"children\":[" + std::to_string(i + 1) + "," + std::to_string(i + 1) + "]}";
        } else {
            dagNodes += "{\"mesh\":0}";
        }
    }
    dagNodes += "]";
    const auto dagGlb = makeGlb(
        std::string(R"({"scenes":[{"nodes":[0]}],)") + dagNodes +
        R"(,"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36}],)"
        R"("meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}]})",
        dummyBin);
    const auto dagRes = Matrix::MeshBuilder::loadGlbFromMemory(dagGlb.data(), dagGlb.size());
    MATRIX_EXPECT_TRUE(dagRes.isOk());
    MATRIX_EXPECT_EQ(dagRes.value().size(), std::size_t{1});

    // 3. Invalid 0x hex number in JSON must be rejected
    const auto hexGlb = makeGlb(R"({"asset":{"version":"2.0"},"accessors":[{"count":0x10}]})", dummyBin);
    MATRIX_EXPECT_TRUE(!Matrix::MeshBuilder::loadGlbFromMemory(hexGlb.data(), hexGlb.size()).isOk());
}

MATRIX_TEST(physics3d_torque_force_at_point_and_spatial_grid_raycast) {
    auto world = Matrix::Physics3D::createPhysicsWorld3D({{0.0f, 0.0f, 0.0f}, 8, 3, 0.0f});

    // Populate a sparse city grid of 121 static boxes across XZ
    Matrix::Physics3D::BodyHandle3D targetBlock{};
    for (int gz = -5; gz <= 5; ++gz) {
        for (int gx = -5; gx <= 5; ++gx) {
            Matrix::Physics3D::ColliderShape3D cs;
            cs.type = Matrix::Physics3D::ShapeType3D::Box;
            cs.halfExtents = {2.0f, 3.0f, 2.0f};
            Matrix::Physics3D::RigidBody3DDesc sDesc;
            sDesc.type = Matrix::Physics3D::BodyType3D::Static;
            sDesc.position = {static_cast<float>(gx) * 30.0f, 0.0f, static_cast<float>(gz) * 30.0f};
            sDesc.shapes.push_back(cs);
            const auto bh = world->createBody(sDesc);
            if (gx == 3 && gz == -2) targetBlock = bh;
        }
    }

    const auto hit = world->raycast({90.0f, 12.0f, -60.0f}, {0.0f, -1.0f, 0.0f}, 20.0f);
    MATRIX_EXPECT_TRUE(hit.hit);
    MATRIX_EXPECT_EQ(hit.body.id, targetBlock.id);
    MATRIX_EXPECT_TRUE(std::abs(hit.point.y - 3.0f) < 0.02f);

    // Verify off-center force generates real angular velocity & torque integration
    Matrix::Physics3D::RigidBody3DDesc dDesc;
    dDesc.type = Matrix::Physics3D::BodyType3D::Dynamic;
    dDesc.position = {0.0f, 0.0f, 0.0f};
    dDesc.gravityScale = 0.0f;
    Matrix::Physics3D::ColliderShape3D box;
    box.type = Matrix::Physics3D::ShapeType3D::Box;
    box.halfExtents = {1.0f, 0.5f, 2.0f};
    dDesc.shapes.push_back(box);
    const auto dyn = world->createBody(dDesc);
    world->applyForceAtPoint(dyn, {40.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.5f});
    world->step(1.0f / 60.0f);
    const Matrix::Vec3 angVel = world->angularVelocity(dyn);
    MATRIX_EXPECT_TRUE(std::abs(angVel.y) > 0.01f);
}

MATRIX_TEST(gltf_ascii_data_uri_and_unbaked_node_transform) {
    // 3 vertices (0,0,0), (1,0,0), (0,1,0) encoded as base64 IEEE754 float3
    const char* kGltfJson =
        R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[{"name":"WheelNode","translation":[3,2,-1],"mesh":0}],)"
        R"("materials":[{"name":"GlassTrim","alphaMode":"BLEND","emissiveFactor":[0.5,0.25,0.1]}],)"
        R"("buffers":[{"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA"}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36}],)"
        R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}],)"
        R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"material":0}]}]})";
    const auto res = Matrix::MeshBuilder::loadGltfFromMemory(
        reinterpret_cast<const std::uint8_t*>(kGltfJson), std::strlen(kGltfJson), {}, false);
    MATRIX_EXPECT_TRUE(res.isOk());
    MATRIX_EXPECT_EQ(res.value().submeshes.size(), std::size_t{1});
    const auto& sub = res.value().submeshes[0];
    MATRIX_EXPECT_TRUE(sub.alphaBlend);
    MATRIX_EXPECT_TRUE(std::abs(sub.emissiveFactor.r - 0.5f) < 0.01f);
    MATRIX_EXPECT_TRUE(std::abs(sub.nodeWorldTransform.m[12] - 3.0f) < 0.01f);
    MATRIX_EXPECT_TRUE(std::abs(sub.nodeWorldTransform.m[13] - 2.0f) < 0.01f);
    MATRIX_EXPECT_TRUE(std::abs(sub.nodeWorldTransform.m[14] - (-1.0f)) < 0.01f);
    MATRIX_EXPECT_TRUE(std::abs(sub.geometry.bounds.min.x - 0.0f) < 0.01f);
}

int main() {
    return MatrixTest::runAll("matrix_unit_3d_systems");
}
