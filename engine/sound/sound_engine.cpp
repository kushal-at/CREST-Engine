#include "matrix/sound/sound_engine.hpp"

#include "matrix/core/logger.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Matrix::Sound {

namespace {

bool endsWithIgnoreCase(std::string_view s, std::string_view suffix) noexcept {
    if (s.size() < suffix.size()) return false;
    const std::size_t off = s.size() - suffix.size();
    for (std::size_t i = 0; i < suffix.size(); ++i) {
        char a = s[off + i];
        char b = suffix[i];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}

} // namespace

SoundEngine::SoundEngine() = default;
SoundEngine::~SoundEngine() { shutdown(); }

Result<void> SoundEngine::initialize(bool headless, const std::string& preferredDeviceId) {
    if (initialized_) {
        return Result<void>::ok();
    }
    auto res = audio_.initialize(headless, preferredDeviceId);
    if (!res) {
        return res;
    }
    initialized_ = true;
    elapsedSeconds_ = 0.0;
    cuesTriggered_ = 0;
    peakL_ = 0.0f;
    peakR_ = 0.0f;
    rms_ = 0.0f;
    MATRIX_LOG_INFO("Sound", std::string("CREST SoundEngine initialized (headless=") +
                                 (headless ? "true" : "false") + ")");
    return Result<void>::ok();
}

void SoundEngine::shutdown() noexcept {
    if (!initialized_) {
        return;
    }
    audio_.shutdown();
    uriCache_.clear();
    cues_.clear();
    initialized_ = false;
}

bool SoundEngine::isInitialized() const noexcept {
    return initialized_;
}

std::uint32_t SoundEngine::nextRngU32() noexcept {
    std::uint32_t x = rngState_;
    x ^= x << 13u;
    x ^= x >> 17u;
    x ^= x << 5u;
    rngState_ = (x != 0u) ? x : 0x9E3779B9u;
    return rngState_;
}

float SoundEngine::nextRngRange(float lo, float hi) noexcept {
    const float u = static_cast<float>(nextRngU32() & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
    return lo + (hi - lo) * u;
}

Audio::SoundHandle SoundEngine::createPreset(SfxPreset preset,
                                             std::uint32_t seed,
                                             float variation,
                                             float pitchScale) {
    return audio_.registerClip(SoundSynth::synthesizePreset(preset, seed, variation, pitchScale));
}

Audio::SoundHandle SoundEngine::createFromRecipe(const SfxRecipe& recipe) {
    return audio_.registerClip(SoundSynth::synthesize(recipe));
}

Result<Audio::SoundHandle> SoundEngine::loadOrSynthesize(const std::string& pathOrUri,
                                                         std::uint32_t seed) {
    if (pathOrUri.empty()) {
        return Result<Audio::SoundHandle>::err(ErrorCode::InvalidArgument, "Empty sound URI");
    }

    const std::string cacheKey = pathOrUri + "#" + std::to_string(seed);
    if (auto it = uriCache_.find(cacheKey); it != uriCache_.end() && it->second.isValid()) {
        return Result<Audio::SoundHandle>::ok(it->second);
    }

    if (pathOrUri.rfind("sfx:", 0) == 0) {
        std::string_view presetStr(pathOrUri.c_str() + 4, pathOrUri.size() - 4);
        SfxPreset preset = SfxPreset::UiClick;
        if (!SoundSynth::parsePresetName(presetStr, preset)) {
            return Result<Audio::SoundHandle>::err(ErrorCode::InvalidArgument,
                                                   "Unknown sfx preset URI: " + pathOrUri);
        }
        const Audio::SoundHandle h = createPreset(preset, seed, 0.0f, 1.0f);
        if (!h.isValid()) {
            return Result<Audio::SoundHandle>::err(ErrorCode::InternalError, "Sound clip bank full");
        }
        uriCache_.emplace(cacheKey, h);
        return Result<Audio::SoundHandle>::ok(h);
    }

    if (endsWithIgnoreCase(pathOrUri, ".crestsfx") || endsWithIgnoreCase(pathOrUri, ".matrixsfx")) {
        auto recRes = SoundSynth::loadRecipeFile(pathOrUri);
        if (!recRes) {
            return Result<Audio::SoundHandle>::err(recRes.error());
        }
        SfxRecipe rec = std::move(recRes.value());
        rec.seed = seed;
        const Audio::SoundHandle h = createFromRecipe(rec);
        if (!h.isValid()) {
            return Result<Audio::SoundHandle>::err(ErrorCode::InternalError, "Sound clip bank full");
        }
        uriCache_.emplace(cacheKey, h);
        return Result<Audio::SoundHandle>::ok(h);
    }

    auto wavRes = audio_.loadWavFile(pathOrUri);
    if (wavRes && wavRes.value().isValid()) {
        uriCache_.emplace(cacheKey, wavRes.value());
    }
    return wavRes;
}

void SoundEngine::registerCue(SoundCueDesc cue) {
    if (cue.name.empty()) {
        return;
    }
    CueRuntime rt;
    rt.desc = std::move(cue);
    cues_[rt.desc.name] = std::move(rt);
}

void SoundEngine::createPresetCue(const std::string& cueName,
                                  SfxPreset preset,
                                  std::uint32_t variantCount,
                                  std::uint32_t baseSeed,
                                  float variation,
                                  Audio::AudioBus bus) {
    SoundCueDesc desc;
    desc.name = cueName;
    desc.bus = bus;
    const std::uint32_t n = std::clamp(variantCount, 1u, 16u);
    desc.variants.reserve(n);
    for (std::uint32_t i = 0; i < n; ++i) {
        const Audio::SoundHandle h = createPreset(preset, baseSeed + i * 7919u, variation, 1.0f);
        if (h.isValid()) {
            desc.variants.push_back(h);
        }
    }
    registerCue(std::move(desc));
}

void SoundEngine::createRecipeCue(const std::string& cueName,
                                  const SfxRecipe& baseRecipe,
                                  std::uint32_t variantCount,
                                  float variation,
                                  Audio::AudioBus bus) {
    SoundCueDesc desc;
    desc.name = cueName;
    desc.bus = bus;
    const std::uint32_t n = std::clamp(variantCount, 1u, 16u);
    desc.variants.reserve(n);
    for (std::uint32_t i = 0; i < n; ++i) {
        const SfxRecipe varRec = SoundSynth::mutateRecipe(baseRecipe, baseRecipe.seed + i * 7919u, variation);
        const Audio::SoundHandle h = createFromRecipe(varRec);
        if (h.isValid()) {
            desc.variants.push_back(h);
        }
    }
    registerCue(std::move(desc));
}

Audio::VoiceHandle SoundEngine::playPreset(SfxPreset preset,
                                           const Audio::PlayParams& params,
                                           std::uint32_t seed,
                                           float variation) {
    const std::string key = std::string("preset:") + SoundSynth::presetName(preset) + "#" +
                            std::to_string(seed) + "#" + std::to_string(static_cast<int>(variation * 100.0f));
    Audio::SoundHandle h{};
    if (auto it = uriCache_.find(key); it != uriCache_.end()) {
        h = it->second;
    } else {
        h = createPreset(preset, seed, variation, 1.0f);
        if (h.isValid()) {
            uriCache_.emplace(key, h);
        }
    }
    if (!h.isValid()) {
        return {};
    }
    ++cuesTriggered_;
    return audio_.play(h, params);
}

Audio::VoiceHandle SoundEngine::playPreset3D(SfxPreset preset,
                                             Vec3 pos,
                                             float volume,
                                             float maxDistance,
                                             std::uint32_t seed) {
    Audio::PlayParams p;
    p.bus = Audio::AudioBus::SFX;
    p.volume = volume;
    p.spatial3D = true;
    p.position3D = pos;
    p.maxDistance = maxDistance;
    return playPreset(preset, p, seed, 0.0f);
}

Audio::VoiceHandle SoundEngine::playCue(const std::string& cueName,
                                        const Audio::PlayParams& baseParams) {
    auto it = cues_.find(cueName);
    if (it == cues_.end() || it->second.desc.variants.empty()) {
        return {};
    }
    CueRuntime& rt = it->second;
    if ((elapsedSeconds_ - rt.lastTriggerSeconds) < static_cast<double>(rt.desc.cooldownSeconds)) {
        return {};
    }
    rt.lastTriggerSeconds = elapsedSeconds_;

    const std::size_t count = rt.desc.variants.size();
    const std::size_t idx = (count == 1u) ? 0u : ((rt.rrCursor + nextRngU32()) % count);
    rt.rrCursor = static_cast<std::uint32_t>((rt.rrCursor + 1u) % count);

    Audio::PlayParams p = baseParams;
    p.bus = rt.desc.bus;
    p.pitch = std::clamp(p.pitch * nextRngRange(rt.desc.pitchMin, rt.desc.pitchMax), 0.25f, 4.0f);
    p.volume = std::max(0.0f, p.volume * nextRngRange(rt.desc.volumeMin, rt.desc.volumeMax));
    p.lowPassAlpha = std::min(p.lowPassAlpha, rt.desc.lowPassAlpha);

    ++cuesTriggered_;
    return audio_.play(rt.desc.variants[idx], p);
}

Audio::VoiceHandle SoundEngine::playCue3D(const std::string& cueName,
                                          Vec3 pos,
                                          float volume,
                                          float maxDistance) {
    Audio::PlayParams p;
    p.volume = volume;
    p.spatial3D = true;
    p.position3D = pos;
    p.maxDistance = maxDistance;
    return playCue(cueName, p);
}

Audio::VoiceHandle SoundEngine::playByUri(const std::string& uri,
                                          const Audio::PlayParams& params,
                                          std::uint32_t seed) {
    if (cues_.find(uri) != cues_.end()) {
        return playCue(uri, params);
    }
    auto res = loadOrSynthesize(uri, seed);
    if (!res || !res.value().isValid()) {
        return {};
    }
    ++cuesTriggered_;
    return audio_.play(res.value(), params);
}

void SoundEngine::update(float dtSeconds) noexcept {
    elapsedSeconds_ += static_cast<double>(std::max(0.0f, dtSeconds));
}

void SoundEngine::setRoomPreset(RoomPreset preset) noexcept {
    switch (preset) {
    case RoomPreset::Dry:       audio_.setReverbMix(0.0f); break;
    case RoomPreset::SmallRoom: audio_.setReverbMix(0.16f); break;
    case RoomPreset::Cave:      audio_.setReverbMix(0.55f); break;
    case RoomPreset::Cathedral: audio_.setReverbMix(0.72f); break;
    case RoomPreset::Outdoors:  audio_.setReverbMix(0.08f); break;
    }
}

void SoundEngine::mixStereoFrames(float* outInterleavedStereo, std::uint32_t frameCount) noexcept {
    audio_.mixStereoFrames(outInterleavedStereo, frameCount);
    if (outInterleavedStereo == nullptr || frameCount == 0u) {
        return;
    }
    float maxL = 0.0f;
    float maxR = 0.0f;
    double sumSq = 0.0;
    for (std::uint32_t f = 0; f < frameCount; ++f) {
        const float l = outInterleavedStereo[f * 2u + 0u];
        const float r = outInterleavedStereo[f * 2u + 1u];
        maxL = std::max(maxL, std::abs(l));
        maxR = std::max(maxR, std::abs(r));
        sumSq += static_cast<double>(l * l + r * r) * 0.5;
    }
    peakL_ = maxL;
    peakR_ = maxR;
    rms_ = static_cast<float>(std::sqrt(sumSq / static_cast<double>(frameCount)));
}

SoundStats SoundEngine::stats() const noexcept {
    SoundStats s;
    s.mixer = audio_.stats();
    s.registeredCues = static_cast<std::uint32_t>(cues_.size());
    s.cachedClips = static_cast<std::uint32_t>(uriCache_.size());
    s.cuesTriggered = cuesTriggered_;
    s.peakLeft = peakL_;
    s.peakRight = peakR_;
    s.rmsLevel = rms_;
    return s;
}

} // namespace Matrix::Sound
