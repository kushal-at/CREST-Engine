#include "test_harness.hpp"

#include "matrix/capi/matrix_capi.h"

#include <cstring>
#include <vector>

MATRIX_TEST(abi_version_and_ping) {
    const MatrixAbiVersion ver = matrix_abi_version();
    MATRIX_EXPECT_EQ(ver.major, MATRIX_ABI_VERSION_MAJOR);
    MATRIX_EXPECT_EQ(ver.minor, MATRIX_ABI_VERSION_MINOR);
    MATRIX_EXPECT_TRUE(matrix_abi_is_compatible(MATRIX_ABI_VERSION_MAJOR, MATRIX_ABI_VERSION_MINOR));
    MATRIX_EXPECT_TRUE(!matrix_abi_is_compatible(MATRIX_ABI_VERSION_MAJOR + 1u, 0u));

    uint64_t out = 0;
    MATRIX_EXPECT_EQ(matrix_abi_ping(20, &out), MATRIX_STATUS_OK);
    MATRIX_EXPECT_EQ(out, uint64_t{41});

    MATRIX_EXPECT_EQ(matrix_abi_ping(20, nullptr), MATRIX_STATUS_INVALID_ARGUMENT);
    MATRIX_EXPECT_TRUE(std::strlen(matrix_last_error_message()) > 0);
}

MATRIX_TEST(capi_struct_size_mismatch_rejected) {
    MatrixEngineConfigC badCfg = matrix_engine_config_default();
    badCfg.struct_size = 1;
    MatrixEngineHandle handle = nullptr;
    MATRIX_EXPECT_EQ(matrix_engine_create(&badCfg, &handle), MATRIX_STATUS_ABI_MISMATCH);
    MATRIX_EXPECT_EQ(handle, nullptr);
}

MATRIX_TEST(capi_headless_engine_lifecycle) {
    MatrixEngineConfigC cfg = matrix_engine_config_default();
    cfg.headless = true;
    cfg.log_to_console = false;
    cfg.target_fps = 0;
    cfg.max_frames = 5;

    MatrixEngineHandle handle = nullptr;
    MATRIX_EXPECT_EQ(matrix_engine_create(&cfg, &handle), MATRIX_STATUS_OK);
    MATRIX_EXPECT_TRUE(handle != nullptr);

    MATRIX_EXPECT_EQ(matrix_engine_run(handle), MATRIX_STATUS_OK);

    MatrixEngineStatsC stats{};
    stats.struct_size = sizeof(stats);
    MATRIX_EXPECT_EQ(matrix_engine_get_stats(handle, &stats), MATRIX_STATUS_OK);
    MATRIX_EXPECT_EQ(stats.total_frames, uint64_t{5});
    MATRIX_EXPECT_TRUE(stats.headless);

    matrix_engine_destroy(handle);
    matrix_engine_destroy(nullptr); // must be safe no-op
}

MATRIX_TEST(capi_generation_safety_and_offscreen_viewport) {
    MatrixEngineConfigC cfg = matrix_engine_config_default();
    cfg.headless = true;
    cfg.log_to_console = false;
    cfg.target_fps = 0;

    MatrixEngineHandle handle = nullptr;
    MATRIX_EXPECT_EQ(matrix_engine_create(&cfg, &handle), MATRIX_STATUS_OK);
    MATRIX_EXPECT_EQ(matrix_scene_load_sample(handle), MATRIX_STATUS_OK);

    uint32_t count = 0;
    MATRIX_EXPECT_EQ(matrix_scene_entity_count(handle, &count), MATRIX_STATUS_OK);
    MATRIX_EXPECT_TRUE(count >= 3u);

    const char* nameStr = "TempBox";
    MatrixStringView nameView{nameStr, std::strlen(nameStr)};
    uint32_t idx = 0, gen = 0;
    MATRIX_EXPECT_EQ(matrix_scene_create_entity(handle, nameView, -1, 0u, &idx, &gen), MATRIX_STATUS_OK);
    MATRIX_EXPECT_EQ(matrix_scene_destroy_entity(handle, idx, gen), MATRIX_STATUS_OK);
    MATRIX_EXPECT_EQ(matrix_scene_set_transform(handle, idx, gen, 1.0f, 2.0f, 0.0f, 1.0f, 1.0f),
                     MATRIX_STATUS_INVALID_ARGUMENT);

    MATRIX_EXPECT_EQ(matrix_editor_set_tile(handle, 0, 0, 1u), MATRIX_STATUS_OK);
    std::vector<uint8_t> rgba(128u * 128u * 4u, 0u);
    uint32_t outW = 0, outH = 0;
    const MatrixStatus renderSt = matrix_editor_render_viewport(
        handle, 128u, 128u, 0.0f, 0.0f, 1.0f, true, rgba.data(), rgba.size(), &outW, &outH);
    if (renderSt == MATRIX_STATUS_OK) {
        MATRIX_EXPECT_EQ(outW, 128u);
        MATRIX_EXPECT_EQ(outH, 128u);
        bool anyNonZero = false;
        for (uint8_t b : rgba) {
            if (b != 0u) {
                anyNonZero = true;
                break;
            }
        }
        MATRIX_EXPECT_TRUE(anyNonZero);
    } else {
        MATRIX_EXPECT_EQ(renderSt, MATRIX_STATUS_NOT_SUPPORTED);
    }

    const uint32_t presetCount = matrix_sound_preset_count();
    MATRIX_EXPECT_TRUE(presetCount >= 30u);
    MATRIX_EXPECT_TRUE(std::strlen(matrix_sound_preset_name(0u)) > 0);

    float peaks[32]{};
    float durSec = 0.0f;
    float rms = 0.0f;
    MATRIX_EXPECT_EQ(matrix_sound_synthesize_preset_preview(
                         0u, 1337u, 0.1f, 1.0f, 0.2f, 0.0f, peaks, 32u, &durSec, &rms),
                     MATRIX_STATUS_OK);
    MATRIX_EXPECT_TRUE(durSec > 0.01f && rms > 0.001f);

    MATRIX_EXPECT_EQ(matrix_sound_play_preset(handle, 0u, 1337u, 0.0f, 1.0f, 0.8f, 0.15f),
                     MATRIX_STATUS_OK);
    MATRIX_EXPECT_EQ(matrix_sound_set_master_volume(handle, 0.9f), MATRIX_STATUS_OK);

    matrix_engine_destroy(handle);
}

int main() {
    return MatrixTest::runAll("matrix_unit_capi");
}
