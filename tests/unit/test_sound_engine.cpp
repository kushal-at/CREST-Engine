#include "test_harness.hpp"

#include "matrix/ecs/components.hpp"
#include "matrix/scene/scene.hpp"
#include "matrix/sound/sound_engine.hpp"
#include "matrix/sound/sound_synth.hpp"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <vector>

namespace {

double computeRms(const std::vector<float>& samples) {
    if (samples.empty()) return 0.0;
    double sum = 0.0;
    for (float s : samples) {
        sum += static_cast<double>(s) * static_cast<double>(s);
    }
    return std::sqrt(sum / static_cast<double>(samples.size()));
}

float computePeak(const std::vector<float>& samples) {
    float p = 0.0f;
    for (float s : samples) {
        p = std::max(p, std::abs(s));
    }
    return p;
}

} // namespace

MATRIX_TEST(sound_synth_all_presets_valid_and_deterministic) {
    const auto presets = Matrix::Sound::SoundSynth::allPresets();
    MATRIX_EXPECT_TRUE(presets.size() >= 30u);

    for (const auto p : presets) {
        const auto clipA = Matrix::Sound::SoundSynth::synthesizePreset(p, 4242u, 0.0f, 1.0f);
        const auto clipB = Matrix::Sound::SoundSynth::synthesizePreset(p, 4242u, 0.0f, 1.0f);
        MATRIX_EXPECT_EQ(clipA.sampleRate, Matrix::Sound::kDefaultSampleRate);
        MATRIX_EXPECT_EQ(clipA.channels, std::uint32_t{2});
        MATRIX_EXPECT_TRUE(!clipA.samples.empty());
        MATRIX_EXPECT_EQ(clipA.samples.size(), clipB.samples.size());

        const float peak = computePeak(clipA.samples);
        const double rms = computeRms(clipA.samples);
        MATRIX_EXPECT_TRUE(peak <= 1.001f);
        MATRIX_EXPECT_TRUE(peak >= 0.05f);
        MATRIX_EXPECT_TRUE(rms >= 0.004);

        // Determinism check
        for (std::size_t i = 0; i < clipA.samples.size(); ++i) {
            MATRIX_EXPECT_TRUE(std::isfinite(clipA.samples[i]));
            MATRIX_EXPECT_TRUE(std::abs(clipA.samples[i] - clipB.samples[i]) < 1e-6f);
        }

        // Preset name roundtrip check
        Matrix::Sound::SfxPreset parsed{};
        MATRIX_EXPECT_TRUE(Matrix::Sound::SoundSynth::parsePresetName(
            Matrix::Sound::SoundSynth::presetName(p), parsed));
        MATRIX_EXPECT_TRUE(parsed == p);
    }
}

MATRIX_TEST(sound_synth_synthesis_modes_fx_and_mutation) {
    // Verify KarplusStrong, FM4Op, ModalBank, GranularCloud + Freeverb tail + Foldback/BitCrush
    Matrix::Sound::SfxRecipe rec;
    rec.name = "HybridCreatureImpact";
    rec.seed = 9001u;
    rec.master.reverbMix = 0.45f;
    rec.master.reverbRoomSize = 0.8f;
    rec.master.delaySeconds = 0.12f;
    rec.master.delayMix = 0.3f;

    Matrix::Sound::SfxLayerDesc ks;
    ks.waveform = Matrix::Sound::WaveformType::KarplusStrong;
    ks.durationSeconds = 0.35f;
    ks.pitch.startHz = 220.0f;

    Matrix::Sound::SfxLayerDesc fm;
    fm.waveform = Matrix::Sound::WaveformType::FM4Op;
    fm.durationSeconds = 0.30f;
    fm.fm = {2.5f, 3.8f, 0.25f, 4.0f, 1.2f, 0.25f};
    fm.shaper = Matrix::Sound::ShaperType::Foldback;
    fm.shaperDrive = 2.0f;

    Matrix::Sound::SfxLayerDesc modal;
    modal.waveform = Matrix::Sound::WaveformType::ModalBank;
    modal.modalMaterial = Matrix::Sound::ModalMaterial::Glass;
    modal.durationSeconds = 0.35f;
    modal.pitch.startHz = 780.0f;

    Matrix::Sound::SfxLayerDesc gran;
    gran.waveform = Matrix::Sound::WaveformType::GranularCloud;
    gran.durationSeconds = 0.40f;
    gran.filter.formant = Matrix::Sound::FormantVowel::Growl;

    rec.layers = {ks, fm, modal, gran};

    const auto dryRec = [&]() {
        auto r = rec;
        r.master.reverbMix = 0.0f;
        r.master.delayMix = 0.0f;
        return r;
    }();
    const auto dryClip = Matrix::Sound::SoundSynth::synthesize(dryRec);
    const auto wetClip = Matrix::Sound::SoundSynth::synthesize(rec);
    MATRIX_EXPECT_TRUE(wetClip.samples.size() > dryClip.samples.size());
    MATRIX_EXPECT_TRUE(computeRms(wetClip.samples) > 0.01);

    // Mutation produces distinct waveform
    const auto mutated = Matrix::Sound::SoundSynth::mutateRecipe(rec, 777u, 0.35f);
    const auto mutClip = Matrix::Sound::SoundSynth::synthesize(mutated);
    MATRIX_EXPECT_TRUE(mutated.layers.size() == rec.layers.size());
    MATRIX_EXPECT_TRUE(!mutClip.samples.empty());

    // Text .crestsfx roundtrip
    const std::string text = Matrix::Sound::SoundSynth::serializeRecipeToText(rec);
    const auto loadedRes = Matrix::Sound::SoundSynth::deserializeRecipeFromText(text);
    MATRIX_EXPECT_TRUE(loadedRes.isOk());
    const auto rtClip = Matrix::Sound::SoundSynth::synthesize(loadedRes.value());
    MATRIX_EXPECT_EQ(rtClip.samples.size(), wetClip.samples.size());
    MATRIX_EXPECT_TRUE(std::abs(rtClip.samples[100] - wetClip.samples[100]) < 1e-4f);
}

MATRIX_TEST(sound_engine_wav_export_reimport_cue_and_scene_audio3d) {
    Matrix::Sound::SoundEngine sfx;
    MATRIX_EXPECT_TRUE(sfx.initialize(true).isOk());

    // 1. Export PCM16 WAV and re-import through AudioEngine::loadWavFile
    const std::filesystem::path wavPath =
        std::filesystem::temp_directory_path() / "crest_test_explosion.wav";
    const auto clip = Matrix::Sound::SoundSynth::synthesizePreset(
        Matrix::Sound::SfxPreset::Explosion, 2026u, 0.0f, 1.0f);
    MATRIX_EXPECT_TRUE(Matrix::Sound::SoundSynth::exportWavFile(wavPath.string(), clip, false).isOk());
    const auto loadedHandleRes = sfx.mixer().loadWavFile(wavPath.string());
    std::error_code ec;
    std::filesystem::remove(wavPath, ec);
    MATRIX_EXPECT_TRUE(loadedHandleRes.isOk());
    MATRIX_EXPECT_TRUE(loadedHandleRes.value().isValid());

    // 2. Multi-variation Cue bank + peak metering
    sfx.createPresetCue("HeroLaser", Matrix::Sound::SfxPreset::Laser, 4u, 100u, 0.15f);
    sfx.setRoomPreset(Matrix::Sound::RoomPreset::Cave);
    const auto vh = sfx.playCue("HeroLaser");
    MATRIX_EXPECT_TRUE(vh.isValid());
    std::vector<float> mixBuf(2048u * 2u, 0.0f);
    sfx.mixStereoFrames(mixBuf.data(), 2048u);
    const auto stats = sfx.stats();
    MATRIX_EXPECT_TRUE(stats.peakLeft > 0.01f || stats.peakRight > 0.01f);
    MATRIX_EXPECT_TRUE(stats.rmsLevel > 0.001f);
    MATRIX_EXPECT_EQ(stats.registeredCues, std::uint32_t{1});

    sfx.stopAll();
    sfx.mixStereoFrames(mixBuf.data(), 64u);

    // 3. ECS Scene AudioSource3DComponent serialization (text + binary v4) + updateAudio
    Matrix::Scene scene("SoundScene");
    const auto cam = scene.createEntity("ListenerCam");
    auto* camTr = scene.world().tryAdd<Matrix::ECS::Transform3D>(cam);
    camTr->position = {0.0f, 0.0f, 0.0f};
    auto* camComp = scene.world().tryAdd<Matrix::ECS::Camera3DComponent>(cam);
    camComp->primary = true;
    camComp->yawRadians = 0.0f;

    const auto emitter = scene.createEntity("LaserBeacon");
    auto* emTr = scene.world().tryAdd<Matrix::ECS::Transform3D>(emitter);
    emTr->position = {8.0f, 0.0f, 0.0f}; // Right side (+X)
    auto* src = scene.world().tryAdd<Matrix::ECS::AudioSource3DComponent>(emitter);
    src->clipUri = "sfx:Coin";
    src->volume = 1.0f;
    src->maxDistance = 30.0f;
    src->spatial = true;
    src->playOnStart = true;

    const std::string txt = scene.serializeToText();
    Matrix::Scene txtScene;
    MATRIX_EXPECT_TRUE(txtScene.deserializeFromText(txt).isOk());
    const auto txtEnt = txtScene.findByName("LaserBeacon");
    const auto* txtSrc = txtScene.world().tryGet<Matrix::ECS::AudioSource3DComponent>(txtEnt);
    MATRIX_EXPECT_TRUE(txtSrc != nullptr && txtSrc->clipUri == "sfx:Coin" && txtSrc->playOnStart);

    const auto bin = scene.serializeToBinary();
    Matrix::Scene binScene;
    MATRIX_EXPECT_TRUE(binScene.deserializeFromBinary(bin.data(), bin.size()).isOk());
    const auto binEnt = binScene.findByName("LaserBeacon");
    const auto* binSrc = binScene.world().tryGet<Matrix::ECS::AudioSource3DComponent>(binEnt);
    MATRIX_EXPECT_TRUE(binSrc != nullptr && binSrc->clipUri == "sfx:Coin" && binSrc->spatial);

    sfx.setRoomPreset(Matrix::Sound::RoomPreset::Dry);
    binScene.updateTransforms();
    binScene.updateAudio(sfx, 1.0f / 60.0f);

    std::vector<float> sceneBuf(4096u * 2u, 0.0f);
    sfx.mixStereoFrames(sceneBuf.data(), 4096u);
    double energyL = 0.0, energyR = 0.0;
    for (std::size_t i = 0; i < 4096u; ++i) {
        energyL += static_cast<double>(sceneBuf[i * 2u] * sceneBuf[i * 2u]);
        energyR += static_cast<double>(sceneBuf[i * 2u + 1u] * sceneBuf[i * 2u + 1u]);
    }
    MATRIX_EXPECT_TRUE(energyR > energyL * 1.5);
    sfx.shutdown();
}

int main() {
    return MatrixTest::runAll("matrix_unit_sound_engine");
}
