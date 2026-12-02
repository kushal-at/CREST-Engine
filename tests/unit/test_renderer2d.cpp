#include "test_harness.hpp"

#include "matrix/core/asset_pack.hpp"
#include "matrix/renderer/rhi_device.hpp"
#include "matrix/renderer/shader_cache.hpp"
#include "matrix/renderer2d/camera2d.hpp"
#include "matrix/renderer2d/renderer2d.hpp"
#include "matrix/renderer2d/texture.hpp"

#include <cmath>
#include <vector>

MATRIX_TEST(camera2d_projection_and_bounds) {
    Matrix::Camera2D cam;
    cam.setViewport(1280, 720);
    cam.position = {100.0f, -50.0f};
    cam.zoom = 2.0f;

    const Matrix::Vec2 worldPt{220.0f, 30.0f};
    const Matrix::Vec2 screenPt = cam.worldToScreen(worldPt);
    const Matrix::Vec2 back = cam.screenToWorld(screenPt);

    MATRIX_EXPECT_TRUE(std::abs(back.x - worldPt.x) < 1e-3f);
    MATRIX_EXPECT_TRUE(std::abs(back.y - worldPt.y) < 1e-3f);

    cam.hasBounds = true;
    cam.minBounds = {0.0f, 0.0f};
    cam.maxBounds = {2000.0f, 2000.0f};
    cam.position = {-500.0f, 5000.0f};
    cam.clampToBounds();
    MATRIX_EXPECT_TRUE(cam.position.x >= 320.0f);
    MATRIX_EXPECT_TRUE(cam.position.y <= 1820.0f);
}

MATRIX_TEST(texture_atlas_uv_regions) {
    Matrix::Texture2D tex;
    tex.handle = Matrix::RHI::TextureHandle{1, 1};
    tex.width = 128;
    tex.height = 64;

    Matrix::TextureAtlas atlas(tex);
    atlas.addRegion("hero", 32, 16, 32, 16);
    const auto hero = atlas.getRegion("hero");
    MATRIX_EXPECT_TRUE(std::abs(hero.uv.x - 0.25f) < 1e-5f);
    MATRIX_EXPECT_TRUE(std::abs(hero.uv.y - 0.25f) < 1e-5f);
    MATRIX_EXPECT_TRUE(std::abs(hero.uv.width - 0.25f) < 1e-5f);
    MATRIX_EXPECT_TRUE(std::abs(hero.uv.height - 0.25f) < 1e-5f);
}

MATRIX_TEST(image_loader_tga_and_defensive_rejection) {
    // Build a valid 2x2 32-bit uncompressed top-left TGA
    std::vector<std::uint8_t> tga(18 + 2 * 2 * 4, 0);
    tga[2] = 2; // uncompressed true-color
    tga[12] = 2;
    tga[14] = 2;
    tga[16] = 32;
    tga[17] = 0x20; // top-left origin
    // BGRA pixel 0 -> RGBA (255, 10, 20, 255)
    tga[18] = 20;
    tga[19] = 10;
    tga[20] = 255;
    tga[21] = 255;

    auto res = Matrix::ImageLoader::loadFromMemory(tga.data(), tga.size());
    MATRIX_EXPECT_TRUE(res.isOk());
    MATRIX_EXPECT_EQ(res.value().width, 2u);
    MATRIX_EXPECT_EQ(res.value().height, 2u);
    MATRIX_EXPECT_EQ(res.value().rgbaPixels[0], std::uint8_t{255});
    MATRIX_EXPECT_EQ(res.value().rgbaPixels[1], std::uint8_t{10});
    MATRIX_EXPECT_EQ(res.value().rgbaPixels[2], std::uint8_t{20});

    // Truncated buffer must fail cleanly
    auto bad = Matrix::ImageLoader::loadFromMemory(tga.data(), 10);
    MATRIX_EXPECT_TRUE(bad.isErr());
}

MATRIX_TEST(shader_cache_key_uniqueness) {
    const auto k1 = Matrix::RHI::ShaderCache::computeKey("vs1", "ps1", "VSMain", "PSMain");
    const auto k2 = Matrix::RHI::ShaderCache::computeKey("vs2", "ps1", "VSMain", "PSMain");
    MATRIX_EXPECT_TRUE(k1 != k2);
}

MATRIX_TEST(renderer2d_batches_1000_sprites_into_single_draw_call) {
    Matrix::RHI::DeviceDesc devDesc;
    devDesc.backend = Matrix::RHI::BackendKind::Null;
    devDesc.width = 1280;
    devDesc.height = 720;

    auto devRes = Matrix::RHI::createRHIDevice(devDesc);
    MATRIX_EXPECT_TRUE(devRes.isOk());
    auto dev = std::move(devRes).value();

    Matrix::Renderer2D renderer(*dev);
    MATRIX_EXPECT_TRUE(renderer.initialize().isOk());

    auto texRes = renderer.createCheckerTexture(32, 32, 8, Matrix::Color::cyan(), Matrix::Color::blue());
    MATRIX_EXPECT_TRUE(texRes.isOk());
    auto tex = texRes.value();

    Matrix::Camera2D cam;
    cam.setViewport(1280, 720);

    renderer.beginScene(cam, Matrix::SortMode::LayerAndTexture);
    for (int i = 0; i < 1000; ++i) {
        Matrix::SpriteDesc s;
        s.texture = tex;
        s.position = {static_cast<float>(i % 40) * 20.0f, static_cast<float>(i / 40) * 20.0f};
        s.size = {16.0f, 16.0f};
        renderer.drawSprite(s);
    }
    MATRIX_EXPECT_TRUE(renderer.endScene().isOk());

    const auto& st = renderer.stats();
    MATRIX_EXPECT_EQ(st.spritesSubmitted, std::uint64_t{1000});
    MATRIX_EXPECT_EQ(st.drawCalls, std::uint64_t{1});
    MATRIX_EXPECT_EQ(st.verticesSubmitted, std::uint64_t{4000});
    MATRIX_EXPECT_EQ(st.trianglesSubmitted, std::uint64_t{2000});

    renderer.destroyTexture(tex);
    renderer.shutdown();
}

MATRIX_TEST(renderer2d_splits_batches_when_exceeding_8_textures_and_supports_9slice_text) {
    Matrix::RHI::DeviceDesc devDesc;
    devDesc.backend = Matrix::RHI::BackendKind::Null;
    auto dev = Matrix::RHI::createRHIDevice(devDesc).value();

    Matrix::Renderer2D renderer(*dev);
    MATRIX_EXPECT_TRUE(renderer.initialize().isOk());

    std::vector<Matrix::Texture2D> textures;
    for (int i = 0; i < 10; ++i) {
        textures.push_back(renderer.createSolidTexture(4, 4, Matrix::Color::white()).value());
    }

    Matrix::Camera2D cam;
    renderer.beginScene(cam, Matrix::SortMode::SubmissionOrder);
    for (int i = 0; i < 10; ++i) {
        Matrix::SpriteDesc s;
        s.texture = textures[static_cast<std::size_t>(i)];
        s.position = {static_cast<float>(i * 30), 0.0f};
        renderer.drawSprite(s);
    }
    MATRIX_EXPECT_TRUE(renderer.endScene().isOk());
    MATRIX_EXPECT_EQ(renderer.stats().drawCalls, std::uint64_t{2});

    // Nine-slice + bitmap text
    renderer.beginScene(cam, Matrix::SortMode::LayerAndTexture);
    Matrix::NineSliceDesc panel;
    panel.texture = textures[0];
    panel.rect = {-100.0f, -50.0f, 200.0f, 100.0f};
    panel.borderLeft = 1.0f;
    panel.borderRight = 1.0f;
    panel.borderTop = 1.0f;
    panel.borderBottom = 1.0f;
    renderer.drawNineSlice(panel);
    renderer.drawText("MATRIX 2D", {-80.0f, -20.0f}, 2.0f, Matrix::Color::amber(), 1);
    MATRIX_EXPECT_TRUE(renderer.endScene().isOk());
    MATRIX_EXPECT_EQ(renderer.stats().spritesSubmitted, std::uint64_t{9 + 8}); // 9 pieces + 8 non-space? Wait: space emits nothing!

    for (auto& t : textures) {
        renderer.destroyTexture(t);
    }
    renderer.shutdown();
}

#if defined(_WIN32)
MATRIX_TEST(d3d12_offscreen_rhi_smoke_and_batch_render) {
    Matrix::RHI::DeviceDesc devDesc;
    devDesc.backend = Matrix::RHI::BackendKind::Direct3D12;
    devDesc.nativeWindowHandle = nullptr; // Offscreen verification
    devDesc.width = 640;
    devDesc.height = 360;
    devDesc.vsync = false;

    auto devRes = Matrix::RHI::createRHIDevice(devDesc);
    MATRIX_EXPECT_TRUE(devRes.isOk());
    auto dev = std::move(devRes).value();

    Matrix::Renderer2D renderer(*dev);
    MATRIX_EXPECT_TRUE(renderer.initialize().isOk());

    auto tex = renderer.createCheckerTexture(32, 32, 8, Matrix::Color::green(), Matrix::Color::black()).value();
    Matrix::Camera2D cam;
    cam.setViewport(640, 360);

    for (int f = 0; f < 3; ++f) {
        renderer.beginScene(cam);
        for (int i = 0; i < 1000; ++i) {
            Matrix::SpriteDesc s;
            s.texture = tex;
            s.position = {static_cast<float>(i % 40) * 14.0f - 280.0f,
                          static_cast<float>(i / 40) * 14.0f - 170.0f};
            s.size = {12.0f, 12.0f};
            s.rotationRadians = static_cast<float>(f) * 0.1f;
            renderer.drawSprite(s);
        }
        MATRIX_EXPECT_TRUE(renderer.endScene().isOk());
    }

    MATRIX_EXPECT_EQ(renderer.stats().spritesSubmitted, std::uint64_t{1000});
    MATRIX_EXPECT_EQ(renderer.stats().drawCalls, std::uint64_t{1});

    renderer.destroyTexture(tex);
    renderer.shutdown();
}

MATRIX_TEST(d3d12_offscreen_composited_hud_begin_pass_resets_frame_flag) {
    Matrix::RHI::DeviceDesc devDesc;
    devDesc.backend = Matrix::RHI::BackendKind::Direct3D12;
    devDesc.nativeWindowHandle = nullptr;
    devDesc.width = 320;
    devDesc.height = 180;
    devDesc.vsync = false;

    auto devRes = Matrix::RHI::createRHIDevice(devDesc);
    MATRIX_EXPECT_TRUE(devRes.isOk());
    auto dev = std::move(devRes).value();

    Matrix::Renderer2D renderer(*dev);
    MATRIX_EXPECT_TRUE(renderer.initialize().isOk());

    Matrix::Camera2D cam;
    cam.setViewport(320, 180);
    cam.position = {160.0f, 90.0f};

    for (int f = 0; f < 3; ++f) {
        MATRIX_EXPECT_TRUE(dev->beginFrame().isOk());
        Matrix::RHI::RenderPassDesc pass;
        pass.clear = true;
        pass.enableDepth = false;
        pass.clearDepth = false;
        renderer.beginPass(cam, Matrix::SortMode::LayerAndTexture, pass, Matrix::RHI::BlendMode::AlphaBlend);
        renderer.drawQuad({160.0f, 90.0f}, {80.0f, 40.0f}, Matrix::Color::cyan());
        renderer.drawText("HUD OK", {20.0f, 20.0f}, 2.0f, Matrix::Color::white());
        MATRIX_EXPECT_TRUE(renderer.endPass().isOk());
        MATRIX_EXPECT_TRUE(dev->endFrame().isOk());
    }

    std::vector<std::uint8_t> rgba;
    std::uint32_t rw = 0, rh = 0;
    MATRIX_EXPECT_TRUE(dev->readbackBackbuffer(rgba, rw, rh).isOk());
    const std::size_t midIdx = (90u * 320u + 160u) * 4u;
    MATRIX_EXPECT_TRUE(rgba.size() > midIdx + 2u);
    MATRIX_EXPECT_TRUE(rgba[midIdx + 1u] > 200u); // Cyan center quad must actually render!

    renderer.shutdown();
}
#endif

MATRIX_TEST(png_encode_decode_and_vfs_assetpack_roundtrip) {
    Matrix::ImageData src;
    src.width = 4;
    src.height = 4;
    src.rgbaPixels.resize(4u * 4u * 4u);
    for (std::uint32_t i = 0; i < 16u; ++i) {
        src.rgbaPixels[i * 4u + 0u] = static_cast<std::uint8_t>(i * 15u);
        src.rgbaPixels[i * 4u + 1u] = static_cast<std::uint8_t>(255u - i * 12u);
        src.rgbaPixels[i * 4u + 2u] = static_cast<std::uint8_t>((i & 1u) ? 200u : 40u);
        src.rgbaPixels[i * 4u + 3u] = static_cast<std::uint8_t>(128u + (i * 7u));
    }
    const auto pngRes = Matrix::ImageLoader::encodePng(src);
    MATRIX_EXPECT_TRUE(pngRes.isOk());
    const auto decRes = Matrix::ImageLoader::loadFromMemory(pngRes.value().data(), pngRes.value().size());
    MATRIX_EXPECT_TRUE(decRes.isOk());
    MATRIX_EXPECT_EQ(decRes.value().width, 4u);
    MATRIX_EXPECT_EQ(decRes.value().height, 4u);
    MATRIX_EXPECT_EQ(decRes.value().rgbaPixels, src.rgbaPixels);

    // Build a valid MXPK v1 archive in memory matching Rust matrix_assets format
    const auto& payload = pngRes.value();
    const std::string assetPath = "assets/sprites/hero.png";
    const auto id = Matrix::AssetId128::fromBytes(payload.data(), payload.size());
    std::vector<std::uint8_t> pack;
    auto pushU32 = [&](std::uint32_t v) {
        pack.push_back(static_cast<std::uint8_t>(v & 0xffu));
        pack.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xffu));
        pack.push_back(static_cast<std::uint8_t>((v >> 16u) & 0xffu));
        pack.push_back(static_cast<std::uint8_t>((v >> 24u) & 0xffu));
    };
    auto pushU64 = [&](std::uint64_t v) {
        pushU32(static_cast<std::uint32_t>(v & 0xffffffffu));
        pushU32(static_cast<std::uint32_t>(v >> 32u));
    };
    pack.insert(pack.end(), {'M', 'X', 'P', 'K'});
    pushU32(1u);
    pushU32(1u);
    pushU32(static_cast<std::uint32_t>(assetPath.size()));
    pack.insert(pack.end(), assetPath.begin(), assetPath.end());
    pushU64(id.low);
    pushU64(id.high);
    pushU64(payload.size());
    pack.insert(pack.end(), payload.begin(), payload.end());

    Matrix::AssetVFS::clearMounts();
    MATRIX_EXPECT_TRUE(Matrix::AssetVFS::mountPackMemory(pack.data(), pack.size()).isOk());
    MATRIX_EXPECT_TRUE(Matrix::AssetVFS::exists(assetPath));
    const auto loadedFromVfs = Matrix::ImageLoader::loadFromFile(assetPath);
    MATRIX_EXPECT_TRUE(loadedFromVfs.isOk());
    MATRIX_EXPECT_EQ(loadedFromVfs.value().rgbaPixels, src.rgbaPixels);
    Matrix::AssetVFS::clearMounts();
}

int main() {
    return MatrixTest::runAll("matrix_unit_renderer2d");
}
