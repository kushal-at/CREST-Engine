#pragma once

#include "matrix/core/result.hpp"
#include "matrix/math/math3d.hpp"
#include "matrix/renderer2d/math2d.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Matrix::Audio {

enum class AudioBus : std::uint8_t {
    Master = 0,
    SFX = 1,
    Music = 2,
    UI = 3,
    Count
};

struct SoundClip {
    std::uint32_t sampleRate = 48000;
    std::uint32_t channels = 1;
    std::vector<float> samples; // Interleaved float [-1, 1]
};

struct SoundHandle {
    std::uint32_t id = 0;
    [[nodiscard]] bool isValid() const noexcept { return id != 0; }
};

struct VoiceHandle {
    std::uint32_t slot = 0;
    std::uint32_t generation = 0;
    [[nodiscard]] bool isValid() const noexcept { return generation != 0; }
};

struct PlayParams {
    AudioBus bus = AudioBus::SFX;
    float volume = 1.0f;
    float pitch = 1.0f;
    bool loop = false;
    bool spatial = false;
    Vec2 position{0.0f, 0.0f};
    bool spatial3D = false;
    Vec3 position3D{0.0f, 0.0f, 0.0f};
    float maxDistance = 800.0f;
    float lowPassAlpha = 1.0f; // 1.0 = bypass, < 1.0 = low-pass
    float fadeInSeconds = 0.0f;
};

struct AudioDeviceInfo {
    std::string id;
    std::string name;
    bool isDefault = false;
};

struct AudioStats {
    std::uint32_t activeVoices = 0;
    std::uint64_t framesMixed = 0;
    std::uint64_t underruns = 0;
    std::uint32_t sampleRate = 48000;
    bool hardwareDeviceActive = false;
};

/// Real-time lock-free audio mixer & WASAPI/Null backend.
/// Audio render callbacks perform zero allocations, zero locks, and zero logging.
class AudioEngine {
public:
    static constexpr std::uint32_t kMaxVoices = 64;

    AudioEngine();
    ~AudioEngine();

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    Result<void> initialize(bool headless = false, const std::string& preferredDeviceId = {});
    void shutdown() noexcept;

    [[nodiscard]] std::vector<AudioDeviceInfo> enumerateOutputDevices() const;

    [[nodiscard]] SoundHandle registerClip(SoundClip clip);
    [[nodiscard]] Result<SoundHandle> loadWavFile(const std::string& path);
    [[nodiscard]] SoundHandle createTone(float freqHz,
                                         float durationSeconds,
                                         float amplitude = 0.35f,
                                         bool squareWave = false);

    VoiceHandle play(SoundHandle sound, const PlayParams& params = {});
    void updateVoice(VoiceHandle voice,
                     float pitch,
                     float volume,
                     float lowPassAlpha = -1.0f) noexcept;
    void updateVoiceSpatial3D(VoiceHandle voice,
                              Vec3 position3D,
                              float pitch,
                              float volume) noexcept;
    void stopVoice(VoiceHandle voice) noexcept;
    void stopAll() noexcept;

    void setBusVolume(AudioBus bus, float volume) noexcept;
    [[nodiscard]] float busVolume(AudioBus bus) const noexcept;
    void setReverbMix(float wetMix) noexcept;
    void setListenerPosition(Vec2 pos) noexcept;
    void setListener3D(Vec3 pos,
                       Vec3 forward = {0.0f, 0.0f, 1.0f},
                       Vec3 up = {0.0f, 1.0f, 0.0f}) noexcept;

    using StereoStreamCallback = void (*)(float* outInterleavedStereo,
                                          std::uint32_t frameCount,
                                          std::uint32_t sampleRate,
                                          void* userData) noexcept;
    /// Installs or clears a lock-free real-time stereo DSP stream callback mixed before reverb/limiting.
    void setStreamCallback(StereoStreamCallback callback, void* userData = nullptr) noexcept;

    /// Directly mixes `frameCount` stereo frames (for headless verification and WASAPI feed).
    /// Lock-free and allocation-free.
    void mixStereoFrames(float* outInterleavedStereo, std::uint32_t frameCount) noexcept;

    [[nodiscard]] AudioStats stats() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace Matrix::Audio
