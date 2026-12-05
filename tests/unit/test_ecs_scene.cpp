#include "test_harness.hpp"

#include "matrix/ecs/components.hpp"
#include "matrix/ecs/ecs.hpp"
#include "matrix/jobs/job_system.hpp"
#include "matrix/memory/memory.hpp"
#include "matrix/physics2d/physics2d.hpp"
#include "matrix/renderer/rhi_device.hpp"
#include "matrix/scene/scene.hpp"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <stdexcept>

namespace {

struct Position {
    float x = 0.0f;
    float y = 0.0f;
};

struct Velocity {
    float vx = 0.0f;
    float vy = 0.0f;
};

struct FrozenTag {};

struct alignas(128) Aligned128Comp {
    float v = 7.0f;
    std::uint8_t pad[124]{};
};

struct ExtraTagA {};
struct ExtraTagB {};

struct ThrowingComp {
    static inline int liveCount = 0;
    static inline bool throwOnConstruct = false;
    int value = 7;
    ThrowingComp() {
        if (throwOnConstruct) {
            throw std::runtime_error("boom");
        }
        ++liveCount;
    }
    ThrowingComp(const ThrowingComp& o) : value(o.value) { ++liveCount; }
    ThrowingComp(ThrowingComp&& o) noexcept : value(o.value) { ++liveCount; }
    ThrowingComp& operator=(ThrowingComp&&) noexcept = default;
    ~ThrowingComp() { --liveCount; }
};

} // namespace

MATRIX_TEST(memory_arenas_and_pool_tracking) {
    const auto before = Matrix::Memory::Tracker::stats(Matrix::Memory::Tag::Temp).liveBytes;
    {
        Matrix::Memory::LinearArena arena(4096, Matrix::Memory::Tag::Temp);
        int* a = arena.emplace<int>(123);
        int* b = arena.emplace<int>(456);
        MATRIX_EXPECT_TRUE(a != nullptr && b != nullptr);
        MATRIX_EXPECT_EQ(*a + *b, 579);
        MATRIX_EXPECT_TRUE(Matrix::Memory::Tracker::stats(Matrix::Memory::Tag::Temp).liveBytes >= before + 4096);

        Matrix::Memory::PoolAllocator pool(32, 8, Matrix::Memory::Tag::Temp);
        void* p1 = pool.allocate();
        void* p2 = pool.allocate();
        MATRIX_EXPECT_EQ(pool.usedSlots(), std::size_t{2});
        pool.deallocate(p1);
        pool.deallocate(p2);
        MATRIX_EXPECT_EQ(pool.usedSlots(), std::size_t{0});
    }
    MATRIX_EXPECT_EQ(Matrix::Memory::Tracker::stats(Matrix::Memory::Tag::Temp).liveBytes, before);
}

MATRIX_TEST(job_system_dependencies_and_parallel_for) {
    Matrix::Jobs::JobSystem jobs;
    jobs.initialize(4);

    std::atomic<int> order{0};
    auto first = jobs.schedule([&]() { order.fetch_add(1); });
    auto second = jobs.schedule([&]() {
        MATRIX_EXPECT_TRUE(order.load() >= 1);
        order.fetch_add(10);
    }, {first});

    jobs.wait(second);
    MATRIX_EXPECT_EQ(order.load(), 11);

    std::atomic<std::size_t> sum{0};
    jobs.parallelFor(1000, 64, [&](std::size_t begin, std::size_t end) {
        std::size_t local = 0;
        for (std::size_t i = begin; i < end; ++i) {
            local += i;
        }
        sum.fetch_add(local);
    });
    MATRIX_EXPECT_EQ(sum.load(), std::size_t{999 * 1000 / 2});
    jobs.shutdown();
}

MATRIX_TEST(ecs_archetype_crud_queries_and_command_buffer) {
    Matrix::ECS::World world;
    auto e1 = world.createEntity();
    auto e2 = world.createEntity();
    auto e3 = world.createEntity();

    world.add<Position>(e1, Position{1.0f, 2.0f});
    world.add<Velocity>(e1, Velocity{3.0f, 4.0f});

    world.add<Position>(e2, Position{10.0f, 20.0f});
    world.add<Velocity>(e2, Velocity{1.0f, 1.0f});
    world.add<FrozenTag>(e2);

    world.add<Position>(e3, Position{5.0f, 5.0f});

    // Filtered query excluding FrozenTag hits only e1
    int movedCount = 0;
    world.eachFiltered<Position, Velocity>(
        Matrix::ECS::Without<FrozenTag>{},
        [&](Matrix::ECS::EntityId, Position& p, const Velocity& v) {
            p.x += v.vx;
            p.y += v.vy;
            ++movedCount;
        });
    MATRIX_EXPECT_EQ(movedCount, 1);
    MATRIX_EXPECT_EQ(world.get<Position>(e1).x, 4.0f);
    MATRIX_EXPECT_EQ(world.get<Position>(e2).x, 10.0f);

    // Deferred command buffer
    Matrix::ECS::CommandBuffer cmd;
    world.each<Position>([&](Matrix::ECS::EntityId id, const Position&) {
        if (id == e3) {
            cmd.destroyEntity(id);
        }
    });
    cmd.flush(world);
    MATRIX_EXPECT_TRUE(!world.isAlive(e3));
    MATRIX_EXPECT_EQ(world.aliveCount(), std::size_t{2});
}

MATRIX_TEST(scene_hierarchy_prefab_undo_and_serialization) {
    Matrix::Scene scene("DemoLevel");
    auto root = scene.createEntity("PlayerRoot");
    auto weapon = scene.createEntity("Weapon", root);

    scene.world().get<Matrix::ECS::Transform2D>(root).position = {100.0f, 50.0f};
    scene.world().get<Matrix::ECS::Transform2D>(weapon).position = {20.0f, 0.0f};
    scene.world().add<Matrix::ECS::SpriteComponent>(weapon, Matrix::ECS::SpriteComponent{});
    scene.updateTransforms();

    const auto& wTr = scene.world().get<Matrix::ECS::Transform2D>(weapon);
    MATRIX_EXPECT_TRUE(std::abs(wTr.worldPosition.x - 120.0f) < 1e-4f);
    MATRIX_EXPECT_TRUE(std::abs(wTr.worldPosition.y - 50.0f) < 1e-4f);

    // Undo / redo transform edit
    Matrix::ECS::Transform2D edited = scene.world().get<Matrix::ECS::Transform2D>(root);
    edited.position = {300.0f, 50.0f};
    scene.applyTransformEdit(root, edited);
    MATRIX_EXPECT_EQ(scene.world().get<Matrix::ECS::Transform2D>(root).position.x, 300.0f);
    MATRIX_EXPECT_TRUE(scene.undo());
    MATRIX_EXPECT_EQ(scene.world().get<Matrix::ECS::Transform2D>(root).position.x, 100.0f);
    MATRIX_EXPECT_TRUE(scene.redo());
    MATRIX_EXPECT_EQ(scene.world().get<Matrix::ECS::Transform2D>(root).position.x, 300.0f);

    // Text .matrixscene round-trip
    const std::string text = scene.serializeToText();
    Matrix::Scene loaded("Empty");
    MATRIX_EXPECT_TRUE(loaded.deserializeFromText(text).isOk());
    MATRIX_EXPECT_EQ(loaded.name(), std::string("DemoLevel"));
    MATRIX_EXPECT_EQ(loaded.world().aliveCount(), std::size_t{2});
    MATRIX_EXPECT_TRUE(!loaded.findByName("Weapon").isNull());

    // Binary .matrixscene.bin round-trip
    const auto bin = scene.serializeToBinary();
    Matrix::Scene binLoaded("Empty");
    MATRIX_EXPECT_TRUE(binLoaded.deserializeFromBinary(bin.data(), bin.size()).isOk());
    MATRIX_EXPECT_EQ(binLoaded.world().aliveCount(), std::size_t{2});
    binLoaded.updateTransforms();
    const auto loadedWeapon = binLoaded.findByName("Weapon");
    MATRIX_EXPECT_TRUE(std::abs(binLoaded.world().get<Matrix::ECS::Transform2D>(loadedWeapon).worldPosition.x - 320.0f) < 1e-4f);
}

MATRIX_TEST(ecs_spawn_batch_and_quoted_scene_components_roundtrip) {
    struct Pos { float x = 0.0f; float y = 0.0f; };
    struct Vel { float vx = 0.0f; };

    Matrix::ECS::World batchWorld;
    batchWorld.spawnBatch<Pos, Vel>(250, [](std::size_t i, Matrix::ECS::EntityId, Pos& p, Vel& v) {
        p = {static_cast<float>(i), static_cast<float>(i * 2)};
        v = {static_cast<float>(i) + 0.5f};
    });
    MATRIX_EXPECT_EQ(batchWorld.aliveCount(), std::size_t{250});
    double sumX = 0.0;
    batchWorld.each<Pos, Vel>([&](Matrix::ECS::EntityId, const Pos& p, const Vel& v) {
        sumX += static_cast<double>(p.x + v.vx);
    });
    MATRIX_EXPECT_TRUE(sumX > 60000.0);

    Matrix::Scene scene("SpecialChars");
    auto e = scene.createEntity("Crate \"pos=1,2\" Hero");
    auto& cam = scene.world().add<Matrix::ECS::CameraComponent>(e, Matrix::ECS::CameraComponent{});
    cam.zoom = 1.75f;
    cam.primary = false;
    cam.pixelPerfect = true;
    auto& tag = scene.world().add<Matrix::ECS::TagComponent>(e, Matrix::ECS::TagComponent{});
    tag.tags = 0xDEADBEEFULL;
    auto& sp = scene.world().add<Matrix::ECS::SpriteComponent>(e, Matrix::ECS::SpriteComponent{});
    sp.size = {64.0f, 32.0f};
    sp.texturePath = "textures/hero sprite.png";
    sp.uv = {0.125f, 0.25f, 0.125f, 0.25f};

    auto combo = scene.createEntity("MeshAndBlankSprite");
    scene.world().add<Matrix::ECS::SpriteComponent>(combo, Matrix::ECS::SpriteComponent{});
    auto& cm3 = scene.world().add<Matrix::ECS::MeshRenderer3DComponent>(combo, Matrix::ECS::MeshRenderer3DComponent{});
    cm3.albedoTexturePath = "textures/3d_only.png";

    const std::string text = scene.serializeToText();
    Matrix::Scene textLoaded;
    MATRIX_EXPECT_TRUE(textLoaded.deserializeFromText(text).isOk());
    auto te = textLoaded.findByName("Crate \"pos=1,2\" Hero");
    MATRIX_EXPECT_TRUE(!te.isNull());
    MATRIX_EXPECT_TRUE(textLoaded.world().has<Matrix::ECS::CameraComponent>(te));
    MATRIX_EXPECT_TRUE(std::abs(textLoaded.world().get<Matrix::ECS::CameraComponent>(te).zoom - 1.75f) < 1e-4f);
    MATRIX_EXPECT_TRUE(textLoaded.world().get<Matrix::ECS::CameraComponent>(te).pixelPerfect);
    MATRIX_EXPECT_EQ(textLoaded.world().get<Matrix::ECS::TagComponent>(te).tags, std::uint64_t{0xDEADBEEFULL});
    MATRIX_EXPECT_EQ(textLoaded.world().get<Matrix::ECS::SpriteComponent>(te).texturePath, std::string("textures/hero sprite.png"));
    MATRIX_EXPECT_TRUE(std::abs(textLoaded.world().get<Matrix::ECS::SpriteComponent>(te).uv.x - 0.125f) < 1e-4f);
    MATRIX_EXPECT_TRUE(std::abs(textLoaded.world().get<Matrix::ECS::SpriteComponent>(te).uv.height - 0.25f) < 1e-4f);
    auto tCombo = textLoaded.findByName("MeshAndBlankSprite");
    MATRIX_EXPECT_EQ(textLoaded.world().get<Matrix::ECS::SpriteComponent>(tCombo).texturePath, std::string(""));

    const auto bin = scene.serializeToBinary();
    Matrix::Scene binLoaded;
    MATRIX_EXPECT_TRUE(binLoaded.deserializeFromBinary(bin.data(), bin.size()).isOk());
    auto be = binLoaded.findByName("Crate \"pos=1,2\" Hero");
    MATRIX_EXPECT_TRUE(!be.isNull());
    MATRIX_EXPECT_TRUE(binLoaded.world().has<Matrix::ECS::CameraComponent>(be));
    MATRIX_EXPECT_EQ(binLoaded.world().get<Matrix::ECS::TagComponent>(be).tags, std::uint64_t{0xDEADBEEFULL});
    MATRIX_EXPECT_EQ(binLoaded.world().get<Matrix::ECS::SpriteComponent>(be).texturePath, std::string("textures/hero sprite.png"));
    MATRIX_EXPECT_TRUE(std::abs(binLoaded.world().get<Matrix::ECS::SpriteComponent>(be).uv.width - 0.125f) < 1e-4f);
}

MATRIX_TEST(scene_rigidbody_serialization_and_renderer_lifetime) {
    Matrix::Scene scene("Level \"One\"");
    auto e = scene.createEntity("PhysBox");
    Matrix::Physics2D::RigidBody2DComponent rb;
    rb.type = Matrix::Physics2D::BodyType::Dynamic;
    rb.shape = Matrix::Physics2D::ShapeType::Circle;
    rb.mass = 2.5f;
    rb.friction = 0.75f;
    rb.restitution = 0.35f;
    rb.gravityScale = 1.5f;
    rb.halfExtents = {14.0f, 18.0f};
    rb.circleRadius = 22.0f;
    rb.fixedRotation = true;
    rb.isTrigger = true;
    scene.world().add<Matrix::Physics2D::RigidBody2DComponent>(e, rb);

    auto& sp = scene.world().add<Matrix::ECS::SpriteComponent>(e, Matrix::ECS::SpriteComponent{});
    sp.texturePath = "nonexistent/missing_texture.png";

    const std::string text = scene.serializeToText();
    Matrix::Scene textLoaded;
    MATRIX_EXPECT_TRUE(textLoaded.deserializeFromText(text).isOk());
    MATRIX_EXPECT_EQ(textLoaded.name(), std::string("Level \"One\""));
    const auto te = textLoaded.findByName("PhysBox");
    MATRIX_EXPECT_TRUE(!te.isNull());
    MATRIX_EXPECT_TRUE(textLoaded.world().has<Matrix::Physics2D::RigidBody2DComponent>(te));
    const auto& trb = textLoaded.world().get<Matrix::Physics2D::RigidBody2DComponent>(te);
    MATRIX_EXPECT_EQ(static_cast<int>(trb.shape), static_cast<int>(Matrix::Physics2D::ShapeType::Circle));
    MATRIX_EXPECT_TRUE(trb.fixedRotation && trb.isTrigger);
    MATRIX_EXPECT_TRUE(std::abs(trb.circleRadius - 22.0f) < 1e-4f);

    const auto bin = scene.serializeToBinary();
    Matrix::Scene binLoaded;
    MATRIX_EXPECT_TRUE(binLoaded.deserializeFromBinary(bin.data(), bin.size()).isOk());
    const auto be = binLoaded.findByName("PhysBox");
    MATRIX_EXPECT_TRUE(!be.isNull());
    MATRIX_EXPECT_TRUE(binLoaded.world().has<Matrix::Physics2D::RigidBody2DComponent>(be));
    const auto& brb = binLoaded.world().get<Matrix::Physics2D::RigidBody2DComponent>(be);
    MATRIX_EXPECT_TRUE(brb.fixedRotation && brb.isTrigger);
    MATRIX_EXPECT_TRUE(std::abs(brb.friction - 0.75f) < 1e-4f);

    // Ensure Scene::render() missing texture does not destroy whiteTexture_, and
    // Scene destruction remains safe even after Renderer2D has already been destroyed.
    auto dev = Matrix::RHI::createRHIDevice({Matrix::RHI::BackendKind::Null}).value();
    auto localScene = std::make_unique<Matrix::Scene>();
    MATRIX_EXPECT_TRUE(localScene->deserializeFromText(text).isOk());
    {
        Matrix::Renderer2D renderer(*dev);
        MATRIX_EXPECT_TRUE(renderer.initialize().isOk());
        Matrix::Camera2D cam;
        renderer.beginScene(cam);
        localScene->render(renderer);
        MATRIX_EXPECT_TRUE(renderer.endScene().isOk());
        // Renderer goes out of scope BEFORE localScene!
        MATRIX_EXPECT_TRUE(renderer.whiteTexture().isValid());
    }
    localScene.reset(); // must not crash or touch destroyed Renderer2D
}

MATRIX_TEST(ecs_concurrent_queries_alignment_and_chunk_reuse) {
    Matrix::ECS::World world;

    // Over-aligned component (> 64B default chunk alignment)
    const auto alignedEnt = world.createEntity();
    auto* alignedPtr = world.tryAdd<Aligned128Comp>(alignedEnt, Aligned128Comp{42.0f});
    MATRIX_EXPECT_TRUE(alignedPtr != nullptr);
    MATRIX_EXPECT_EQ(reinterpret_cast<std::uintptr_t>(alignedPtr) % 128u, std::uintptr_t{0});

    // Spawn > 4 chunks of entities across distinct archetypes and recycle half to verify chunk hint reuse
    std::vector<Matrix::ECS::EntityId> spawned;
    spawned.reserve(1024);
    for (int i = 0; i < 1024; ++i) {
        const auto e = world.createEntity();
        world.add<Position>(e, Position{static_cast<float>(i), 1.0f});
        world.add<Velocity>(e, Velocity{1.0f, 0.0f});
        if ((i & 1) == 0) {
            world.add<ExtraTagA>(e);
        } else {
            world.add<ExtraTagB>(e);
        }
        spawned.push_back(e);
    }

    for (std::size_t i = 0; i < spawned.size(); i += 4) {
        world.destroyEntity(spawned[i]);
    }
    for (int i = 0; i < 128; ++i) {
        const auto e = world.createEntity();
        world.add<Position>(e, Position{99.0f, 2.0f});
        world.add<Velocity>(e, Velocity{0.0f, 1.0f});
        world.add<ExtraTagA>(e);
    }

    // Verify Without<...> distinct signatures never collide or alias in queryCache_
    std::size_t countNoA = 0;
    world.eachFiltered<Position>(Matrix::ECS::Without<ExtraTagA>{},
                                 [&](Matrix::ECS::EntityId, const Position&) { ++countNoA; });
    std::size_t countNoB = 0;
    world.eachFiltered<Position>(Matrix::ECS::Without<ExtraTagB>{},
                                 [&](Matrix::ECS::EntityId, const Position&) { ++countNoB; });
    MATRIX_EXPECT_EQ(countNoA, std::size_t{512});
    MATRIX_EXPECT_EQ(countNoB, std::size_t{384});

    // Concurrent read-only systems running first-time unseen queries against SystemScheduler
    Matrix::Jobs::JobSystem jobs;
    jobs.initialize(4);
    MATRIX_EXPECT_TRUE(jobs.isInitialized());

    Matrix::ECS::SystemScheduler sched;
    Matrix::ECS::Signature readPos;
    readPos.set(Matrix::ECS::ComponentRegistry::idOf<Position>());
    Matrix::ECS::Signature readVel;
    readVel.set(Matrix::ECS::ComponentRegistry::idOf<Velocity>());
    Matrix::ECS::Signature readAligned;
    readAligned.set(Matrix::ECS::ComponentRegistry::idOf<Aligned128Comp>());

    std::atomic<std::size_t> q1{0}, q2{0}, q3{0}, q4{0};
    sched.addSystem({"Q1", readPos, {}, [&](Matrix::ECS::World& w, double) {
        std::size_t c = 0;
        w.each<Position>([&](Matrix::ECS::EntityId, const Position&) { ++c; });
        q1.store(c);
    }});
    sched.addSystem({"Q2", readVel, {}, [&](Matrix::ECS::World& w, double) {
        std::size_t c = 0;
        w.each<Velocity>([&](Matrix::ECS::EntityId, const Velocity&) { ++c; });
        q2.store(c);
    }});
    sched.addSystem({"Q3", readPos, {}, [&](Matrix::ECS::World& w, double) {
        std::size_t c = 0;
        w.eachFiltered<Position>(Matrix::ECS::Without<ExtraTagB>{},
                                 [&](Matrix::ECS::EntityId, const Position&) { ++c; });
        q3.store(c);
    }});
    sched.addSystem({"Q4", readAligned, {}, [&](Matrix::ECS::World& w, double) {
        std::size_t c = 0;
        w.each<Aligned128Comp>([&](Matrix::ECS::EntityId, const Aligned128Comp&) { ++c; });
        q4.store(c);
    }});

    for (int step = 0; step < 8; ++step) {
        sched.run(world, 0.016, &jobs);
    }
    MATRIX_EXPECT_EQ(q1.load(), std::size_t{896});
    MATRIX_EXPECT_EQ(q2.load(), std::size_t{896});
    MATRIX_EXPECT_EQ(q3.load(), std::size_t{384});
    MATRIX_EXPECT_EQ(q4.load(), std::size_t{1});

    jobs.shutdown();
}

MATRIX_TEST(ecs_exception_safety_scene_guards_and_jobsystem_drain) {
    ThrowingComp::liveCount = 0;
    {
        Matrix::ECS::World w;
        const auto e = w.createEntity();
        ThrowingComp::throwOnConstruct = false;
        w.add<Position>(e, Position{5.0f, 6.0f});

        ThrowingComp::throwOnConstruct = true;
        bool caughtAdd = false;
        try {
            (void)w.tryAdd<ThrowingComp>(e);
        } catch (const std::runtime_error&) {
            caughtAdd = true;
        }
        MATRIX_EXPECT_TRUE(caughtAdd);
        MATRIX_EXPECT_EQ(ThrowingComp::liveCount, 0);
        MATRIX_EXPECT_TRUE(w.isAlive(e));
        MATRIX_EXPECT_TRUE(w.has<Position>(e));

        bool caughtBatch = false;
        try {
            w.spawnBatch<Position, ThrowingComp>(2, [](std::size_t, Matrix::ECS::EntityId, Position&, ThrowingComp&) {});
        } catch (const std::runtime_error&) {
            caughtBatch = true;
        }
        MATRIX_EXPECT_TRUE(caughtBatch);
        MATRIX_EXPECT_EQ(ThrowingComp::liveCount, 0);
        MATRIX_EXPECT_EQ(w.aliveCount(), std::size_t{1});
        ThrowingComp::throwOnConstruct = false;
    }
    MATRIX_EXPECT_EQ(ThrowingComp::liveCount, 0);

    // Crafted tiny binary buffer claiming 2M entities must fail cleanly without OOM
    Matrix::Scene scene(R"(My "Quoted" Scene)");
    std::vector<std::uint8_t> corruptBin(32u, 0u);
    corruptBin[0] = 'M'; corruptBin[1] = 'X'; corruptBin[2] = 'S'; corruptBin[3] = 'B';
    corruptBin[4] = 4; // version 4
    // name len = 0 (bytes 8..11), count = 2,000,000 (0x001E8480 LE at bytes 12..15)
    corruptBin[12] = 0x80; corruptBin[13] = 0x84; corruptBin[14] = 0x1E; corruptBin[15] = 0x00;
    MATRIX_EXPECT_TRUE(!scene.deserializeFromBinary(corruptBin.data(), corruptBin.size()).isOk());

    // Quoted scene name roundtrip & atomic saveTextFile
    const auto txt = scene.serializeToText();
    Matrix::Scene reloaded;
    MATRIX_EXPECT_TRUE(reloaded.deserializeFromText(txt).isOk());
    MATRIX_EXPECT_EQ(reloaded.name(), std::string(R"(My "Quoted" Scene)"));

    const auto tmpScene = (std::filesystem::temp_directory_path() / "crest_atomic_test.matrixscene").string();
    MATRIX_EXPECT_TRUE(scene.saveTextFile(tmpScene).isOk());
    MATRIX_EXPECT_TRUE(!std::filesystem::exists(tmpScene + ".tmp"));
    std::error_code ec;
    std::filesystem::remove(tmpScene, ec);

    // JobSystem shutdown must drain already-scheduled tasks so handles don't deadlock
    Matrix::Jobs::JobSystem jobs;
    jobs.initialize(2);
    std::atomic<int> doneCount{0};
    std::vector<Matrix::Jobs::JobHandle> handles;
    for (int i = 0; i < 16; ++i) {
        handles.push_back(jobs.schedule([&]() { doneCount.fetch_add(1); }));
    }
    jobs.shutdown();
    for (const auto& h : handles) {
        MATRIX_EXPECT_TRUE(h.isDone());
    }
    MATRIX_EXPECT_EQ(doneCount.load(), 16);
}

int main() {
    return MatrixTest::runAll("matrix_unit_ecs_scene");
}
