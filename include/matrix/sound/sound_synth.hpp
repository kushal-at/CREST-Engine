#pragma once

#include "matrix/audio/audio.hpp"
#include "matrix/core/result.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Matrix::Sound {

inline constexpr std::uint32_t kDefaultSampleRate = 48000u;
inline constexpr std::uint32_t kMaxSfxLayers = 8u;

enum class WaveformType : std::uint8_t {
    Sine = 0,
    Square = 1,
    Triangle = 2,
    Sawtooth = 3,
    Pulse = 4,
    WhiteNoise = 5,
    PinkNoise = 6,
    BrownNoise = 7,
    CrackleNoise = 8,
    FM4Op = 9,
    KarplusStrong = 10,
    ModalBank = 11,
    GranularCloud = 12
};

enum class FilterType : std::uint8_t {
    None = 0,
    LowPass = 1,
    HighPass = 2,
    BandPass = 3,
    Notch = 4,
    Peaking = 5
};

enum class FormantVowel : std::uint8_t {
    None = 0,
    Growl = 1,
    Ah = 2,
    Ee = 3,
    Oo = 4,
    Robot = 5
};

enum class ShaperType : std::uint8_t {
    None = 0,
    SoftClip = 1,
    HardClip = 2,
    Overdrive = 3,
    Foldback = 4,
    BitCrush = 5
};

enum class ModalMaterial : std::uint8_t {
    Wood = 0,
    Metal = 1,
    Glass = 2,
    Stone = 3,
    HollowDrum = 4,
    Bell = 5,
    Coin = 6
};

enum class SfxPreset : std::uint16_t {
    UiClick = 0,
    UiHover,
    UiConfirm,
    UiError,
    Coin,
    Powerup,
    Jump,
    Laser,
    Teleport,
    Explosion,
    Gunshot,
    RifleShot,
    SwordSlash,
    ShieldHit,
    HitHurt,
    PlasmaCharge,
    MagicCast,
    FootstepGrass,
    FootstepStone,
    FootstepWood,
    WoodImpact,
    MetalClang,
    GlassShatter,
    Splash,
    Whoosh,
    WindLoop,
    FireCrackle,
    RainLoop,
    Thunder,
    MonsterGrowl,
    EngineIdle,
    Count
};

struct EnvelopeDesc {
    float attackSeconds = 0.005f;
    float decaySeconds = 0.08f;
    float sustainLevel = 0.5f;
    float holdSeconds = 0.05f;
    float releaseSeconds = 0.12f;
    float punchBoost = 0.0f; // Adds sharp initial transient decay
};

struct PitchEnvDesc {
    float startHz = 440.0f;
    float endHz = 440.0f;
    float slideAccelHzPerSec = 0.0f;
    float curveExponent = 1.0f;
    float vibratoRateHz = 0.0f;
    float vibratoDepthSemitones = 0.0f;
    float arpeggioSemitones = 0.0f;
    float arpeggioStepSeconds = 0.0f;
};

struct FmOperatorDesc {
    float modRatio = 2.0f;
    float modIndex = 2.5f;
    float modDecaySeconds = 0.25f;
    float mod2Ratio = 3.5f;
    float mod2Index = 0.8f;
    float feedback = 0.1f;
};

struct GranularDesc {
    float grainDurationMs = 28.0f;
    float densityHz = 45.0f;
    float pitchScatter = 0.25f;
    float stereoSpread = 0.7f;
    bool noiseExcitation = true;
};

struct FilterDesc {
    FilterType type = FilterType::None;
    float cutoffHz = 2400.0f;
    float endCutoffHz = 2400.0f;
    float q = 1.0f;
    float gainDb = 0.0f;
    float lfoRateHz = 0.0f;
    float lfoDepthHz = 0.0f;
    FormantVowel formant = FormantVowel::None;
};

struct SfxLayerDesc {
    std::string name = "Layer";
    bool enabled = true;
    WaveformType waveform = WaveformType::Sine;
    ModalMaterial modalMaterial = ModalMaterial::Metal;
    float modalBrightness = 0.65f;
    float modalDamping = 1.0f;

    float startDelaySeconds = 0.0f;
    float durationSeconds = 0.35f;
    float gain = 0.8f;
    float pan = 0.0f; // -1 left .. +1 right

    float dutyCycle = 0.5f;
    float dutySweep = 0.0f;
    float ringModHz = 0.0f;

    EnvelopeDesc envelope{};
    PitchEnvDesc pitch{};
    FmOperatorDesc fm{};
    GranularDesc granular{};
    FilterDesc filter{};

    ShaperType shaper = ShaperType::None;
    float shaperDrive = 2.0f;
    std::uint32_t crushBits = 8;
    std::uint32_t downsampleFactor = 1;
};

struct MasterFxDesc {
    bool stereoOutput = true;
    float masterGain = 1.0f;
    float phaserOffsetMs = 0.0f;
    float phaserSweepMsPerSec = 0.0f;
    float delaySeconds = 0.0f;
    float delayFeedback = 0.3f;
    float delayMix = 0.0f;
    float delayCrossPan = 0.6f;
    float reverbRoomSize = 0.55f;
    float reverbDamping = 0.45f;
    float reverbMix = 0.0f;
    float chorusMix = 0.0f;
    float chorusRateHz = 1.2f;
    float chorusDepthMs = 4.0f;
    float pitchMultiplier = 1.0f;
    bool normalizePeak = true;
    float normalizeTarget = 0.92f;
    bool softLimit = true;
};

struct SfxRecipe {
    std::string name = "CustomSFX";
    std::uint32_t seed = 1337u;
    std::uint32_t sampleRate = kDefaultSampleRate;
    std::vector<SfxLayerDesc> layers;
    MasterFxDesc master{};
};

class SoundSynth {
public:
    [[nodiscard]] static const char* presetName(SfxPreset preset) noexcept;
    [[nodiscard]] static bool parsePresetName(std::string_view name, SfxPreset& outPreset) noexcept;
    [[nodiscard]] static std::vector<SfxPreset> allPresets();

    [[nodiscard]] static SfxRecipe makePresetRecipe(SfxPreset preset, std::uint32_t seed = 1337u);
    [[nodiscard]] static SfxRecipe mutateRecipe(const SfxRecipe& base,
                                                std::uint32_t seed,
                                                float amount = 0.15f);

    [[nodiscard]] static Audio::SoundClip synthesize(const SfxRecipe& recipe);
    [[nodiscard]] static Audio::SoundClip synthesizePreset(SfxPreset preset,
                                                           std::uint32_t seed = 1337u,
                                                           float variation = 0.0f,
                                                           float pitchScale = 1.0f);

    [[nodiscard]] static std::string serializeRecipeToText(const SfxRecipe& recipe);
    [[nodiscard]] static Result<SfxRecipe> deserializeRecipeFromText(std::string_view text);
    [[nodiscard]] static Result<void> saveRecipeFile(const std::string& path, const SfxRecipe& recipe);
    [[nodiscard]] static Result<SfxRecipe> loadRecipeFile(const std::string& path);

    [[nodiscard]] static Result<void> exportWavFile(const std::string& path,
                                                    const Audio::SoundClip& clip,
                                                    bool float32 = false);
    [[nodiscard]] static std::vector<float> computeWaveformPeaks(const Audio::SoundClip& clip,
                                                                 std::uint32_t bucketCount = 64u);
};

} // namespace Matrix::Sound
