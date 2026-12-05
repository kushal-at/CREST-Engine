#pragma once

#include "matrix/audio/audio.hpp"
#include "matrix/core/result.hpp"
#include "matrix/sound/sound_synth.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Matrix::Sound {

enum class RoomPreset : std::uint8_t {
    Dry = 0,
    SmallRoom = 1,
    Cave = 2,
    Cathedral = 3,
    Outdoors = 4
};

struct SoundCueDesc {
    std::string name;
    Audio::AudioBus bus = Audio::AudioBus::SFX;
    std::vector<Audio::SoundHandle> variants;
    float pitchMin = 0.94f;
    float pitchMax = 1.06f;
    float volumeMin = 0.90f;
    float volumeMax = 1.00f;
    float cooldownSeconds = 0.03f;
    float lowPassAlpha = 1.0f;
};

struct SoundStats {
    Audio::AudioStats mixer{};
    std::uint32_t registeredCues = 0;
    std::uint32_t cachedClips = 0;
    std::uint64_t cuesTriggered = 0;
    float peakLeft = 0.0f;
    float peakRight = 0.0f;
    float rmsLevel = 0.0f;
};

/// High-level CREST Sound Engine orchestrating procedural synthesis, SoundCue variation banks,
/// .crestsfx recipes, spatial 2D/3D playback, and real-time metering over AudioEngine.
class SoundEngine {
public:
    SoundEngine();
    ~SoundEngine();

    SoundEngine(const SoundEngine&) = delete;
    SoundEngine& operator=(const SoundEngine&) = delete;

    Result<void> initialize(bool headless = false, const std::string& preferredDeviceId = {});
    void shutdown() noexcept;
    [[nodiscard]] bool isInitialized() const noexcept;

    [[nodiscard]] Audio::AudioEngine& mixer() noexcept { return audio_; }
    [[nodiscard]] const Audio::AudioEngine& mixer() const noexcept { return audio_; }

    // Procedural clip creation & caching
    [[nodiscard]] Audio::SoundHandle createPreset(SfxPreset preset,
                                                  std::uint32_t seed = 1337u,
                                                  float variation = 0.0f,
                                                  float pitchScale = 1.0f);
    [[nodiscard]] Audio::SoundHandle createFromRecipe(const SfxRecipe& recipe);
    [[nodiscard]] Result<Audio::SoundHandle> loadOrSynthesize(const std::string& pathOrUri,
                                                              std::uint32_t seed = 1337u);

    // Multi-variation cue banks
    void registerCue(SoundCueDesc cue);
    void createPresetCue(const std::string& cueName,
                         SfxPreset preset,
                         std::uint32_t variantCount = 4u,
                         std::uint32_t baseSeed = 1337u,
                         float variation = 0.12f,
                         Audio::AudioBus bus = Audio::AudioBus::SFX);
    void createRecipeCue(const std::string& cueName,
                         const SfxRecipe& baseRecipe,
                         std::uint32_t variantCount = 4u,
                         float variation = 0.12f,
                         Audio::AudioBus bus = Audio::AudioBus::SFX);

    Audio::VoiceHandle playPreset(SfxPreset preset,
                                  const Audio::PlayParams& params = {},
                                  std::uint32_t seed = 1337u,
                                  float variation = 0.0f);
    Audio::VoiceHandle playPreset3D(SfxPreset preset,
                                    Vec3 pos,
                                    float volume = 1.0f,
                                    float maxDistance = 40.0f,
                                    std::uint32_t seed = 1337u);
    Audio::VoiceHandle playCue(const std::string& cueName,
                               const Audio::PlayParams& baseParams = {});
    Audio::VoiceHandle playCue3D(const std::string& cueName,
                                 Vec3 pos,
                                 float volume = 1.0f,
                                 float maxDistance = 40.0f);
    Audio::VoiceHandle playByUri(const std::string& uri,
                                 const Audio::PlayParams& params = {},
                                 std::uint32_t seed = 1337u);

    void stopVoice(Audio::VoiceHandle voice) noexcept { audio_.stopVoice(voice); }
    void stopAll() noexcept { audio_.stopAll(); }
    void updateVoiceSpatial3D(Audio::VoiceHandle voice,
                              Vec3 position3D,
                              float pitch,
                              float volume) noexcept {
        audio_.updateVoiceSpatial3D(voice, position3D, pitch, volume);
    }

    // Studio bus, room & listener controls
    void update(float dtSeconds) noexcept;
    void setBusVolume(Audio::AudioBus bus, float volume) noexcept { audio_.setBusVolume(bus, volume); }
    [[nodiscard]] float busVolume(Audio::AudioBus bus) const noexcept { return audio_.busVolume(bus); }
    void setRoomPreset(RoomPreset preset) noexcept;
    void setListener2D(Vec2 pos) noexcept { audio_.setListenerPosition(pos); }
    void setListener3D(Vec3 pos,
                       Vec3 forward = {0.0f, 0.0f, 1.0f},
                       Vec3 up = {0.0f, 1.0f, 0.0f}) noexcept {
        audio_.setListener3D(pos, forward, up);
    }

    void mixStereoFrames(float* outInterleavedStereo, std::uint32_t frameCount) noexcept;
    [[nodiscard]] SoundStats stats() const noexcept;

private:
    struct CueRuntime {
        SoundCueDesc desc;
        double lastTriggerSeconds = -10.0;
        std::uint32_t rrCursor = 0;
    };

    std::uint32_t nextRngU32() noexcept;
    float nextRngRange(float lo, float hi) noexcept;

    Audio::AudioEngine audio_;
    bool initialized_ = false;
    double elapsedSeconds_ = 0.0;
    std::uint32_t rngState_ = 0xCAFEBABEu;
    std::uint64_t cuesTriggered_ = 0;

    std::unordered_map<std::string, Audio::SoundHandle> uriCache_;
    std::unordered_map<std::string, CueRuntime> cues_;

    float peakL_ = 0.0f;
    float peakR_ = 0.0f;
    float rms_ = 0.0f;
};

} // namespace Matrix::Sound
