#include "test_harness.hpp"

#include "matrix/animation/animation.hpp"
#include "matrix/renderer/rhi_device.hpp"
#include "matrix/tilemap/tilemap.hpp"

#include <cmath>

MATRIX_TEST(animation_tween_state_machine_and_2bone_ik) {
    Matrix::Animation::TweenFloat tw{0.0f, 100.0f, 1.0f, 0.0f, Matrix::Animation::Easing::Linear, false};
    MATRIX_EXPECT_TRUE(std::abs(tw.update(0.5f) - 50.0f) < 1e-4f);
    MATRIX_EXPECT_TRUE(std::abs(tw.update(0.5f) - 100.0f) < 1e-4f);
    MATRIX_EXPECT_TRUE(tw.finished);

    Matrix::Animation::AnimationStateMachine sm;
    Matrix::Animation::AnimationClip idle;
    idle.name = "Idle";
    idle.duration = 1.0f;
    idle.xTrack = {{0.0f, 0.0f}, {1.0f, 10.0f}};
    sm.addClip(idle);

    Matrix::Animation::AnimationClip run;
    run.name = "Run";
    run.duration = 0.5f;
    run.xTrack = {{0.0f, 20.0f}, {0.5f, 40.0f}};
    run.events = {{0.25f, "Footstep"}};
    sm.addClip(run);
    sm.addTransition("Idle", {"Run", "StartRun", 0.1f});

    sm.update(0.2f);
    sm.trigger("StartRun");
    MATRIX_EXPECT_EQ(sm.currentState(), std::string("Run"));
    bool sawFootstep = false;
    sm.update(0.3f, [&](const std::string& ev) {
        if (ev == "Footstep") {
            sawFootstep = true;
        }
    });
    MATRIX_EXPECT_TRUE(sawFootstep);

    Matrix::Animation::Skeleton2D skel;
    skel.bones.push_back({"Upper", -1, {0.0f, 0.0f}, 0.0f, 50.0f, {}, {}, 0.0f});
    skel.bones.push_back({"Lower", 0, {50.0f, 0.0f}, 0.0f, 50.0f, {}, {}, 0.0f});
    MATRIX_EXPECT_TRUE(skel.solveTwoBoneIK(0, 1, {70.0f, 30.0f}, true));
    const float dx = skel.bones[1].worldEnd.x - 70.0f;
    const float dy = skel.bones[1].worldEnd.y - 30.0f;
    MATRIX_EXPECT_TRUE(std::sqrt(dx * dx + dy * dy) < 1e-2f);
}

MATRIX_TEST(tilemap_chunks_autotile_render_and_serialization) {
    Matrix::Tilemap::TileMap map(32.0f, 32.0f, Matrix::Tilemap::MapProjection::Orthogonal);
    map.registerTile({1, true, false, 1, 0.0f, Matrix::Color::white()});
    map.setTile(0, 0, 1);
    map.setTile(1, 0, 1);
    map.setTile(0, 1, 1);
    map.setTile(-1, 0, 1);

    MATRIX_EXPECT_TRUE(map.isSolid(0, 0));
    MATRIX_EXPECT_EQ(map.autoTileMask4(0, 0, 1), std::uint8_t{2 | 4 | 8});

    const std::string txt = map.serializeToText();
    Matrix::Tilemap::TileMap loaded;
    loaded.registerTile({1, true, false, 1, 0.0f, Matrix::Color::white()});
    MATRIX_EXPECT_TRUE(loaded.deserializeFromText(txt).isOk());
    MATRIX_EXPECT_TRUE(loaded.isSolid(-1, 0));

    auto dev = Matrix::RHI::createRHIDevice({Matrix::RHI::BackendKind::Null}).value();
    Matrix::Renderer2D renderer(*dev);
    MATRIX_EXPECT_TRUE(renderer.initialize().isOk());
    Matrix::Camera2D cam;
    renderer.beginScene(cam);
    map.render(renderer, cam, renderer.whiteTexture(), 1);
    MATRIX_EXPECT_TRUE(renderer.endScene().isOk());
    MATRIX_EXPECT_EQ(renderer.stats().spritesSubmitted, std::uint64_t{4});
    renderer.shutdown();
}

MATRIX_TEST(tilemap_hex_roundtrip_and_header_deserialization) {
    Matrix::Tilemap::TileMap hex(40.0f, 36.0f, Matrix::Tilemap::MapProjection::Hexagonal);
    hex.registerTile({2, true, false, 1, 0.0f, Matrix::Color::green()});
    hex.setTile(3, 5, 2); // odd row with x offset

    const auto worldCenter = hex.tileToWorld(3, 5);
    const auto picked = hex.worldToTile({worldCenter.x + 3.0f, worldCenter.y - 2.0f});
    MATRIX_EXPECT_EQ(picked.first, std::int32_t{3});
    MATRIX_EXPECT_EQ(picked.second, std::int32_t{5});

    const std::string saved = hex.serializeToText();
    Matrix::Tilemap::TileMap restored;
    MATRIX_EXPECT_TRUE(restored.deserializeFromText(saved).isOk());
    const auto restoredCenter = restored.tileToWorld(3, 5);
    const auto restoredPicked = restored.worldToTile(restoredCenter);
    MATRIX_EXPECT_EQ(restoredPicked.first, std::int32_t{3});
    MATRIX_EXPECT_EQ(restoredPicked.second, std::int32_t{5});
    MATRIX_EXPECT_EQ(restored.getTile(3, 5), std::uint16_t{2});
}

MATRIX_TEST(tilemap_tileset_grid_and_non_square_atlas_roundtrip) {
    Matrix::Tilemap::TileMap map(32.0f, 32.0f, Matrix::Tilemap::MapProjection::Orthogonal);
    map.setTileset("assets/generated/scenes/demo/tiles.png", 16u, 10u);
    map.registerTile({17, true, false, 1, 6.0f, Matrix::Color::white()});
    map.setTile(-2, 3, 17);

    const std::string text = map.serializeToText();
    MATRIX_EXPECT_TRUE(text.find("tileset=assets/generated/scenes/demo/tiles.png") != std::string::npos);
    MATRIX_EXPECT_TRUE(text.find("tileset_grid=16,10") != std::string::npos);

    Matrix::Tilemap::TileMap loaded;
    MATRIX_EXPECT_TRUE(loaded.deserializeFromText(text).isOk());
    MATRIX_EXPECT_EQ(loaded.tilesetPath(), std::string("assets/generated/scenes/demo/tiles.png"));
    MATRIX_EXPECT_EQ(loaded.tilesetCols(), std::uint32_t{16});
    MATRIX_EXPECT_EQ(loaded.tilesetRows(), std::uint32_t{10});
    MATRIX_EXPECT_TRUE(loaded.isSolid(-2, 3));
}

int main() {
    return MatrixTest::runAll("matrix_unit_animation_tilemap");
}
