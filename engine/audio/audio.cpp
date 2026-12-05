#include "matrix/audio/audio.hpp"
#include "matrix/core/asset_pack.hpp"
#include "matrix/core/logger.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <fstream>
#include <mutex>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>
#elif defined(__ANDROID__)
#include <aaudio/AAudio.h>
#include <chrono>
#endif

namespace Matrix::Audio {

namespace {

constexpr std::uint32_t kCommandQueueSize = 512;
constexpr std::uint32_t kReverbDelaySamples = 4800; // ~100ms @ 48kHz

enum class AudioCmdType : std::uint8_t {
    Play = 0,
    StopVoice = 1,
    StopAll = 2,
    UpdateVoice = 3,
    UpdateSpatial3D = 4
};

struct AudioCommand {
    AudioCmdType type = AudioCmdType::Play;
    std::uint32_t clipIndex = 0;
    std::uint32_t voiceSlot = 0;
    std::uint32_t voiceGen = 0;
    PlayParams params{};
};

struct VoiceSlot {
    bool active = false;
    std::uint32_t generation = 1;
    std::uint32_t clipIndex = 0;
    double cursorFrames = 0.0;
    PlayParams params{};
    float fadeGain = 1.0f;
    float lpPrevL = 0.0f;
    float lpPrevR = 0.0f;
};

std::uint16_t readU16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(p[0]) |
           static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[1]) << 8u);
}

std::uint32_t readU32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8u) |
           (static_cast<std::uint32_t>(p[2]) << 16u) |
           (static_cast<std::uint32_t>(p[3]) << 24u);
}

} // namespace

struct AudioEngine::Impl {
    static constexpr std::uint32_t kMaxClips = 1024;

    std::array<SoundClip, kMaxClips> clips;
    std::atomic<std::uint32_t> clipCount{0};
    std::mutex clipRegMutex;

    std::array<VoiceSlot, kMaxVoices> voices;
    std::array<std::atomic<bool>, kMaxVoices> slotBusyHints{};
    std::array<AudioCommand, kCommandQueueSize> cmdRing;
    std::atomic_flag producerLock = ATOMIC_FLAG_INIT;
    std::atomic<std::uint32_t> cmdWrite{0};
    std::atomic<std::uint32_t> cmdRead{0};

    std::array<std::atomic<float>, static_cast<std::size_t>(AudioBus::Count)> busVolumes{};
    std::atomic<float> reverbMix{0.0f};
    std::atomic<float> listenerX{0.0f};
    std::atomic<float> listenerY{0.0f};
    std::atomic<float> listenerZ{0.0f};
    std::atomic<float> listenerRightX{1.0f};
    std::atomic<float> listenerRightY{0.0f};
    std::atomic<float> listenerRightZ{0.0f};

    std::array<float, kReverbDelaySamples * 2> reverbBuffer{};
    std::uint32_t reverbCursor = 0;

    std::atomic<std::uint32_t> activeVoiceCount{0};
    std::atomic<std::uint64_t> framesMixed{0};
    std::atomic<std::uint64_t> underruns{0};
    std::uint32_t outputSampleRate = 48000;
    bool initialized = false;
    bool hardwareActive = false;

    std::atomic<bool> audioThreadRunning{false};
    std::thread audioThread;

    std::atomic<AudioEngine::StereoStreamCallback> streamCallback{nullptr};
    std::atomic<void*> streamUserData{nullptr};
    std::atomic<bool> streamInFlight{false};

    Impl() {
        for (auto& v : busVolumes) {
            v.store(1.0f, std::memory_order_relaxed);
        }
    }

    bool pushCommand(const AudioCommand& cmd) noexcept {
        while (producerLock.test_and_set(std::memory_order_acquire)) {
        }
        const std::uint32_t w = cmdWrite.load(std::memory_order_relaxed);
        const std::uint32_t next = (w + 1u) % kCommandQueueSize;
        if (next == cmdRead.load(std::memory_order_acquire)) {
            producerLock.clear(std::memory_order_release);
            return false;
        }
        cmdRing[w] = cmd;
        cmdWrite.store(next, std::memory_order_release);
        producerLock.clear(std::memory_order_release);
        return true;
    }

    void processCommandsInAudioThread() noexcept {
        std::uint32_t r = cmdRead.load(std::memory_order_relaxed);
        const std::uint32_t w = cmdWrite.load(std::memory_order_acquire);
        while (r != w) {
            const AudioCommand& cmd = cmdRing[r];
            if (cmd.type == AudioCmdType::Play) {
                auto& v = voices[cmd.voiceSlot];
                v.active = true;
                v.generation = cmd.voiceGen;
                v.clipIndex = cmd.clipIndex;
                v.cursorFrames = 0.0;
                v.params = cmd.params;
                v.fadeGain = (cmd.params.fadeInSeconds > 0.001f) ? 0.0f : 1.0f;
                v.lpPrevL = 0.0f;
                v.lpPrevR = 0.0f;
                slotBusyHints[cmd.voiceSlot].store(true, std::memory_order_relaxed);
            } else if (cmd.type == AudioCmdType::StopVoice) {
                auto& v = voices[cmd.voiceSlot];
                if (v.active && v.generation == cmd.voiceGen) {
                    v.active = false;
                    slotBusyHints[cmd.voiceSlot].store(false, std::memory_order_relaxed);
                }
            } else if (cmd.type == AudioCmdType::UpdateVoice) {
                auto& v = voices[cmd.voiceSlot];
                if (v.active && v.generation == cmd.voiceGen) {
                    v.params.pitch = cmd.params.pitch;
                    v.params.volume = cmd.params.volume;
                    if (cmd.params.lowPassAlpha >= 0.0f) {
                        v.params.lowPassAlpha = cmd.params.lowPassAlpha;
                    }
                }
            } else if (cmd.type == AudioCmdType::UpdateSpatial3D) {
                auto& v = voices[cmd.voiceSlot];
                if (v.active && v.generation == cmd.voiceGen) {
                    v.params.spatial3D = true;
                    v.params.position3D = cmd.params.position3D;
                    v.params.pitch = cmd.params.pitch;
                    v.params.volume = cmd.params.volume;
                }
            } else if (cmd.type == AudioCmdType::StopAll) {
                for (std::uint32_t s = 0; s < kMaxVoices; ++s) {
                    voices[s].active = false;
                    slotBusyHints[s].store(false, std::memory_order_relaxed);
                }
            }
            r = (r + 1u) % kCommandQueueSize;
        }
        cmdRead.store(r, std::memory_order_release);
    }

    void mix(float* outStereo, std::uint32_t frameCount) noexcept {
        if (outStereo == nullptr || frameCount == 0) {
            return;
        }
        std::memset(outStereo, 0, static_cast<std::size_t>(frameCount) * 2u * sizeof(float));
        processCommandsInAudioThread();

        const float masterVol = busVolumes[static_cast<std::size_t>(AudioBus::Master)].load(
            std::memory_order_relaxed);
        const float listX = listenerX.load(std::memory_order_relaxed);
        const float listY = listenerY.load(std::memory_order_relaxed);
        const float listZ = listenerZ.load(std::memory_order_relaxed);
        const float rightX = listenerRightX.load(std::memory_order_relaxed);
        const float rightY = listenerRightY.load(std::memory_order_relaxed);
        const float rightZ = listenerRightZ.load(std::memory_order_relaxed);
        const float wet = std::clamp(reverbMix.load(std::memory_order_relaxed), 0.0f, 0.7f);

        std::uint32_t activeNow = 0;
        for (std::uint32_t slotIdx = 0; slotIdx < kMaxVoices; ++slotIdx) {
            auto& v = voices[slotIdx];
            if (!v.active) {
                slotBusyHints[slotIdx].store(false, std::memory_order_relaxed);
                continue;
            }
            if (v.clipIndex >= clipCount.load(std::memory_order_acquire)) {
                v.active = false;
                continue;
            }
            const SoundClip& clip = clips[v.clipIndex];
            const std::uint32_t clipFrames =
                clip.channels > 0 ? static_cast<std::uint32_t>(clip.samples.size() / clip.channels) : 0u;
            if (clipFrames == 0) {
                v.active = false;
                continue;
            }

            const float busVol = busVolumes[static_cast<std::size_t>(v.params.bus)].load(
                std::memory_order_relaxed);
            float gainL = v.params.volume * busVol * masterVol;
            float gainR = gainL;

            if (v.params.spatial3D && v.params.maxDistance > 0.1f) {
                const float dx = v.params.position3D.x - listX;
                const float dy = v.params.position3D.y - listY;
                const float dz = v.params.position3D.z - listZ;
                const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                const float atten = std::clamp(1.0f - (dist / v.params.maxDistance), 0.0f, 1.0f);
                const float dirScale = (dist > 1e-4f) ? (1.0f / dist) : 0.0f;
                const float pan = std::clamp((dx * rightX + dy * rightY + dz * rightZ) * dirScale, -1.0f, 1.0f);
                gainL *= atten * (1.0f - std::max(0.0f, pan) * 0.75f);
                gainR *= atten * (1.0f + std::min(0.0f, pan) * 0.75f);
            } else if (v.params.spatial && v.params.maxDistance > 1.0f) {
                const float dx = v.params.position.x - listX;
                const float dy = v.params.position.y - listY;
                const float dist = std::sqrt(dx * dx + dy * dy);
                const float atten = std::clamp(1.0f - (dist / v.params.maxDistance), 0.0f, 1.0f);
                const float pan = std::clamp(dx / v.params.maxDistance, -1.0f, 1.0f);
                gainL *= atten * (1.0f - std::max(0.0f, pan) * 0.7f);
                gainR *= atten * (1.0f + std::min(0.0f, pan) * 0.7f);
            }

            const double step = (static_cast<double>(clip.sampleRate) /
                                 static_cast<double>(outputSampleRate)) *
                                std::max(0.05, static_cast<double>(v.params.pitch));
            const float lpAlpha = std::clamp(v.params.lowPassAlpha, 0.01f, 1.0f);
            const float fadeStep = (v.params.fadeInSeconds > 0.001f)
                                       ? (1.0f / (v.params.fadeInSeconds *
                                                  static_cast<float>(outputSampleRate)))
                                       : 1.0f;

            for (std::uint32_t f = 0; f < frameCount; ++f) {
                if (v.cursorFrames >= static_cast<double>(clipFrames)) {
                    if (v.params.loop) {
                        v.cursorFrames = std::fmod(v.cursorFrames, static_cast<double>(clipFrames));
                    } else {
                        v.active = false;
                        break;
                    }
                }

                const std::uint32_t i0 = static_cast<std::uint32_t>(v.cursorFrames);
                const std::uint32_t i1 =
                    (i0 + 1u < clipFrames) ? (i0 + 1u) : (v.params.loop ? 0u : i0);
                const float frac = static_cast<float>(v.cursorFrames - static_cast<double>(i0));

                float sL = 0.0f;
                float sR = 0.0f;
                if (clip.channels == 1) {
                    const float a = clip.samples[i0];
                    const float b = clip.samples[i1];
                    sL = sR = a + (b - a) * frac;
                } else {
                    const float aL = clip.samples[i0 * 2u];
                    const float bL = clip.samples[i1 * 2u];
                    const float aR = clip.samples[i0 * 2u + 1u];
                    const float bR = clip.samples[i1 * 2u + 1u];
                    sL = aL + (bL - aL) * frac;
                    sR = aR + (bR - aR) * frac;
                }

                v.lpPrevL += lpAlpha * (sL - v.lpPrevL);
                v.lpPrevR += lpAlpha * (sR - v.lpPrevR);
                v.fadeGain = std::min(1.0f, v.fadeGain + fadeStep);

                outStereo[f * 2u + 0u] += v.lpPrevL * gainL * v.fadeGain;
                outStereo[f * 2u + 1u] += v.lpPrevR * gainR * v.fadeGain;
                v.cursorFrames += step;
            }

            if (v.active) {
                ++activeNow;
                slotBusyHints[slotIdx].store(true, std::memory_order_relaxed);
            } else {
                slotBusyHints[slotIdx].store(false, std::memory_order_relaxed);
            }
        }

        // Invoke optional custom real-time DSP stream (lock-free, zero allocation)
        if (streamCallback.load(std::memory_order_acquire) != nullptr) {
            streamInFlight.store(true, std::memory_order_seq_cst);
            if (auto* cbActive = streamCallback.load(std::memory_order_acquire)) {
                cbActive(outStereo, frameCount, outputSampleRate,
                         streamUserData.load(std::memory_order_relaxed));
            }
            streamInFlight.store(false, std::memory_order_release);
        }

        // Optional simple stereo feedback reverb + soft limiter
        for (std::uint32_t f = 0; f < frameCount; ++f) {
            float l = outStereo[f * 2u + 0u];
            float r = outStereo[f * 2u + 1u];
            if (wet > 0.001f) {
                const std::uint32_t idx = reverbCursor * 2u;
                const float dL = reverbBuffer[idx + 0u];
                const float dR = reverbBuffer[idx + 1u];
                reverbBuffer[idx + 0u] = l + dR * 0.35f;
                reverbBuffer[idx + 1u] = r + dL * 0.35f;
                reverbCursor = (reverbCursor + 1u) % kReverbDelaySamples;
                l = l * (1.0f - wet) + dL * wet;
                r = r * (1.0f - wet) + dR * wet;
            }
            outStereo[f * 2u + 0u] = std::clamp(l, -1.0f, 1.0f);
            outStereo[f * 2u + 1u] = std::clamp(r, -1.0f, 1.0f);
        }

        activeVoiceCount.store(activeNow, std::memory_order_relaxed);
        framesMixed.fetch_add(frameCount, std::memory_order_relaxed);
    }

#if defined(_WIN32)
    void wasapiThreadMain(std::string preferredId) {
        using Microsoft::WRL::ComPtr;
        const HRESULT hrCom = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool needUninit = SUCCEEDED(hrCom);

        ComPtr<IMMDeviceEnumerator> enumerator;
        ComPtr<IMMDevice> device;
        ComPtr<IAudioClient> audioClient;
        ComPtr<IAudioRenderClient> renderClient;

        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                       IID_PPV_ARGS(&enumerator)))) {
            if (!preferredId.empty()) {
                int wlen = MultiByteToWideChar(CP_UTF8, 0, preferredId.c_str(), -1, nullptr, 0);
                if (wlen > 0) {
                    std::wstring wid(static_cast<std::size_t>(wlen), L'\0');
                    MultiByteToWideChar(CP_UTF8, 0, preferredId.c_str(), -1, wid.data(), wlen);
                    (void)enumerator->GetDevice(wid.c_str(), &device);
                }
            }
            if (!device) {
                (void)enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
            }
        }

        WAVEFORMATEX* mixFmt = nullptr;
        UINT32 bufferFrames = 0;
        if (device && SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                                 reinterpret_cast<void**>(audioClient.GetAddressOf())))) {
            if (SUCCEEDED(audioClient->GetMixFormat(&mixFmt)) && mixFmt != nullptr) {
                WAVEFORMATEX req{};
                req.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
                req.nChannels = 2;
                req.nSamplesPerSec = mixFmt->nSamplesPerSec;
                req.wBitsPerSample = 32;
                req.nBlockAlign = 8;
                req.nAvgBytesPerSec = req.nSamplesPerSec * req.nBlockAlign;
                outputSampleRate = req.nSamplesPerSec;

                const REFERENCE_TIME hnsDuration = 200000; // 20 ms
                if (SUCCEEDED(audioClient->Initialize(
                        AUDCLNT_SHAREMODE_SHARED,
                        AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                        hnsDuration, 0, &req, nullptr))) {
                    if (SUCCEEDED(audioClient->GetBufferSize(&bufferFrames)) &&
                        SUCCEEDED(audioClient->GetService(IID_PPV_ARGS(&renderClient))) &&
                        SUCCEEDED(audioClient->Start())) {
                        hardwareActive = true;
                    }
                }
                CoTaskMemFree(mixFmt);
            }
        }

        while (audioThreadRunning.load(std::memory_order_acquire)) {
            if (hardwareActive && renderClient && audioClient) {
                UINT32 padding = 0;
                const HRESULT padHr = audioClient->GetCurrentPadding(&padding);
                if (FAILED(padHr)) {
                    MATRIX_LOG_WARN("Audio", "WASAPI device invalidated or unavailable; switching to silent loop");
                    hardwareActive = false;
                    renderClient.Reset();
                    audioClient.Reset();
                    Sleep(50);
                    continue;
                }
                if (padding == 0) {
                    underruns.fetch_add(1, std::memory_order_relaxed);
                }
                const UINT32 avail = (bufferFrames > padding) ? (bufferFrames - padding) : 0u;
                if (avail > 0) {
                    BYTE* pData = nullptr;
                    if (SUCCEEDED(renderClient->GetBuffer(avail, &pData)) && pData != nullptr) {
                        mix(reinterpret_cast<float*>(pData), avail);
                        (void)renderClient->ReleaseBuffer(avail, 0);
                    }
                }
                Sleep(4);
            } else {
                Sleep(20);
            }
        }

        if (audioClient && hardwareActive) {
            audioClient->Stop();
        }
        hardwareActive = false;
        if (needUninit) {
            CoUninitialize();
        }
    }
#elif defined(__ANDROID__)
    std::atomic<bool> aaudioDisconnected{false};

    static aaudio_data_callback_result_t aaudioDataCallback(
        AAudioStream* /*stream*/, void* userData, void* audioData, int32_t numFrames) {
        auto* self = static_cast<Impl*>(userData);
        if (self == nullptr || audioData == nullptr || numFrames <= 0) {
            return AAUDIO_CALLBACK_RESULT_CONTINUE;
        }
        self->mix(static_cast<float*>(audioData), static_cast<std::uint32_t>(numFrames));
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }

    static void aaudioErrorCallback(
        AAudioStream* /*stream*/, void* userData, aaudio_result_t error) {
        auto* self = static_cast<Impl*>(userData);
        if (self != nullptr && error == AAUDIO_ERROR_DISCONNECTED) {
            self->aaudioDisconnected.store(true, std::memory_order_release);
        }
    }

    AAudioStream* openAAudioStream() noexcept {
        AAudioStreamBuilder* builder = nullptr;
        if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK || builder == nullptr) {
            return nullptr;
        }
        AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
        AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_FLOAT);
        AAudioStreamBuilder_setChannelCount(builder, 2);
        AAudioStreamBuilder_setSampleRate(builder, 48000);
        AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
        AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
        AAudioStreamBuilder_setDataCallback(builder, &Impl::aaudioDataCallback, this);
        AAudioStreamBuilder_setErrorCallback(builder, &Impl::aaudioErrorCallback, this);

        AAudioStream* stream = nullptr;
        const aaudio_result_t openRes = AAudioStreamBuilder_openStream(builder, &stream);
        AAudioStreamBuilder_delete(builder);
        if (openRes != AAUDIO_OK || stream == nullptr) {
            return nullptr;
        }

        const int32_t rate = AAudioStream_getSampleRate(stream);
        if (rate > 0) {
            outputSampleRate = static_cast<std::uint32_t>(rate);
        }
        if (AAudioStream_requestStart(stream) != AAUDIO_OK) {
            AAudioStream_close(stream);
            return nullptr;
        }
        return stream;
    }

    void aaudioThreadMain() {
        AAudioStream* stream = openAAudioStream();
        hardwareActive = (stream != nullptr);
        if (hardwareActive) {
            MATRIX_LOG_INFO("Audio", "Initialized Android AAudio low-latency stereo output");
        } else {
            MATRIX_LOG_WARN("Audio", "AAudio stream unavailable; running silent mixer fallback");
        }

        while (audioThreadRunning.load(std::memory_order_acquire)) {
            if (aaudioDisconnected.exchange(false, std::memory_order_acq_rel)) {
                if (stream != nullptr) {
                    AAudioStream_requestStop(stream);
                    AAudioStream_close(stream);
                    stream = nullptr;
                }
                hardwareActive = false;
                stream = openAAudioStream();
                hardwareActive = (stream != nullptr);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }

        if (stream != nullptr) {
            AAudioStream_requestStop(stream);
            AAudioStream_close(stream);
            stream = nullptr;
        }
        hardwareActive = false;
    }
#endif
};

AudioEngine::AudioEngine() : impl_(std::make_unique<Impl>()) {}
AudioEngine::~AudioEngine() { shutdown(); }

Result<void> AudioEngine::initialize(bool headless, const std::string& preferredDeviceId) {
    if (impl_->initialized) {
        return Result<void>::ok();
    }
    impl_->initialized = true;
    impl_->framesMixed.store(0, std::memory_order_relaxed);
    impl_->underruns.store(0, std::memory_order_relaxed);

#if defined(_WIN32)
    if (!headless) {
        impl_->audioThreadRunning.store(true, std::memory_order_release);
        impl_->audioThread = std::thread([this, preferredDeviceId]() {
            impl_->wasapiThreadMain(preferredDeviceId);
        });
    }
#elif defined(__ANDROID__)
    (void)preferredDeviceId;
    if (!headless) {
        impl_->audioThreadRunning.store(true, std::memory_order_release);
        impl_->audioThread = std::thread([this]() {
            impl_->aaudioThreadMain();
        });
    }
#else
    (void)headless;
    (void)preferredDeviceId;
#endif
    return Result<void>::ok();
}

void AudioEngine::shutdown() noexcept {
    if (!impl_ || !impl_->initialized) {
        return;
    }
    impl_->audioThreadRunning.store(false, std::memory_order_release);
    if (impl_->audioThread.joinable()) {
        impl_->audioThread.join();
    }
    impl_->initialized = false;
}

std::vector<AudioDeviceInfo> AudioEngine::enumerateOutputDevices() const {
    std::vector<AudioDeviceInfo> out;
#if defined(_WIN32)
    using Microsoft::WRL::ComPtr;
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needUninit = SUCCEEDED(hr);
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                   IID_PPV_ARGS(&enumerator)))) {
        ComPtr<IMMDeviceCollection> coll;
        if (SUCCEEDED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &coll))) {
            UINT count = 0;
            coll->GetCount(&count);
            for (UINT i = 0; i < count; ++i) {
                ComPtr<IMMDevice> dev;
                if (SUCCEEDED(coll->Item(i, &dev))) {
                    LPWSTR wid = nullptr;
                    std::string idStr;
                    if (SUCCEEDED(dev->GetId(&wid)) && wid != nullptr) {
                        int len = WideCharToMultiByte(CP_UTF8, 0, wid, -1, nullptr, 0, nullptr, nullptr);
                        if (len > 1) {
                            idStr.resize(static_cast<std::size_t>(len - 1));
                            WideCharToMultiByte(CP_UTF8, 0, wid, -1, idStr.data(), len, nullptr, nullptr);
                        }
                        CoTaskMemFree(wid);
                    }
                    out.push_back(AudioDeviceInfo{idStr, "WASAPI Render Device #" + std::to_string(i), i == 0});
                }
            }
        }
    }
    if (needUninit) {
        CoUninitialize();
    }
#elif defined(__ANDROID__)
    out.push_back(AudioDeviceInfo{"aaudio_default", "Android AAudio Low-Latency Output", true});
#endif
    if (out.empty()) {
        out.push_back(AudioDeviceInfo{"null", "Null Audio Device", true});
    }
    return out;
}

SoundHandle AudioEngine::registerClip(SoundClip clip) {
    if (clip.sampleRate == 0u || clip.channels == 0u || clip.samples.empty()) {
        return SoundHandle{0};
    }
    std::lock_guard<std::mutex> lock(impl_->clipRegMutex);
    const std::uint32_t idx = impl_->clipCount.load(std::memory_order_relaxed);
    if (idx >= Impl::kMaxClips) {
        return SoundHandle{0};
    }
    impl_->clips[idx] = std::move(clip);
    impl_->clipCount.store(idx + 1u, std::memory_order_release);
    return SoundHandle{idx + 1u};
}

Result<SoundHandle> AudioEngine::loadWavFile(const std::string& path) {
    auto fileRes = AssetVFS::readFile(path, 64u * 1024u * 1024u);
    if (!fileRes) {
        return Result<SoundHandle>::err(fileRes.error());
    }
    std::vector<std::uint8_t> bytes = std::move(fileRes).value();
    if (bytes.size() < 44u) {
        return Result<SoundHandle>::err(ErrorCode::IoFailure, "Invalid WAV size: " + path);
    }

    if (std::memcmp(bytes.data(), "RIFF", 4) != 0 || std::memcmp(bytes.data() + 8, "WAVE", 4) != 0) {
        return Result<SoundHandle>::err(ErrorCode::IoFailure, "Not a RIFF/WAVE file");
    }

    std::uint16_t audioFmt = 0;
    std::uint16_t channels = 0;
    std::uint32_t sampleRate = 48000;
    std::uint16_t bitsPerSample = 0;
    std::size_t dataOffset = 0;
    std::uint32_t dataSize = 0;

    std::size_t pos = 12;
    while (pos + 8 <= bytes.size()) {
        const std::uint32_t chunkSize = readU32(bytes.data() + pos + 4);
        if (pos + 8 + chunkSize > bytes.size()) {
            break;
        }
        if (std::memcmp(bytes.data() + pos, "fmt ", 4) == 0 && chunkSize >= 16) {
            const std::uint8_t* f = bytes.data() + pos + 8;
            audioFmt = readU16(f);
            channels = readU16(f + 2);
            sampleRate = readU32(f + 4);
            bitsPerSample = readU16(f + 14);
        } else if (std::memcmp(bytes.data() + pos, "data", 4) == 0) {
            dataOffset = pos + 8;
            dataSize = chunkSize;
        }
        pos += 8 + chunkSize + (chunkSize & 1u);
    }

    if (dataOffset == 0 || sampleRate == 0u || sampleRate > 384000u ||
        (channels != 1 && channels != 2) ||
        !((audioFmt == 1 && bitsPerSample == 16) || (audioFmt == 3 && bitsPerSample == 32))) {
        return Result<SoundHandle>::err(ErrorCode::NotSupported,
                                      "Only valid PCM16 or Float32 mono/stereo WAV supported");
    }

    const std::uint32_t frameBytes = static_cast<std::uint32_t>(bitsPerSample / 8u) * channels;
    if (frameBytes == 0u || dataSize < frameBytes || dataOffset + dataSize > bytes.size()) {
        return Result<SoundHandle>::err(ErrorCode::IoFailure, "Truncated or empty WAV data chunk");
    }

    SoundClip clip;
    clip.sampleRate = sampleRate;
    clip.channels = channels;
    const std::size_t sampleCount = dataSize / (bitsPerSample / 8u);
    clip.samples.resize(sampleCount);
    if (audioFmt == 1) {
        const auto* src = reinterpret_cast<const std::int16_t*>(bytes.data() + dataOffset);
        for (std::size_t i = 0; i < sampleCount; ++i) {
            clip.samples[i] = static_cast<float>(src[i]) / 32768.0f;
        }
    } else {
        std::memcpy(clip.samples.data(), bytes.data() + dataOffset, sampleCount * sizeof(float));
    }
    return Result<SoundHandle>::ok(registerClip(std::move(clip)));
}

SoundHandle AudioEngine::createTone(float freqHz,
                                    float durationSeconds,
                                    float amplitude,
                                    bool squareWave) {
    SoundClip clip;
    clip.sampleRate = 48000;
    clip.channels = 1;
    const std::size_t count = static_cast<std::size_t>(
        std::max(64.0f, durationSeconds * static_cast<float>(clip.sampleRate)));
    clip.samples.resize(count);
    constexpr float kTwoPi = 6.28318530718f;
    for (std::size_t i = 0; i < count; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(clip.sampleRate);
        const float env = 1.0f - (static_cast<float>(i) / static_cast<float>(count));
        const float s = std::sin(kTwoPi * freqHz * t);
        const float wave = squareWave ? (s >= 0.0f ? 1.0f : -1.0f) : s;
        clip.samples[i] = wave * amplitude * env;
    }
    return registerClip(std::move(clip));
}

VoiceHandle AudioEngine::play(SoundHandle sound, const PlayParams& params) {
    if (!sound.isValid() || sound.id > impl_->clipCount.load(std::memory_order_acquire)) {
        return {};
    }
    static std::atomic<std::uint32_t> nextSlotCursor{0};
    static std::atomic<std::uint32_t> nextGen{1};

    std::uint32_t slot = UINT32_MAX;
    const std::uint32_t start = nextSlotCursor.load(std::memory_order_relaxed) % kMaxVoices;
    for (std::uint32_t i = 0; i < kMaxVoices; ++i) {
        const std::uint32_t candidate = (start + i) % kMaxVoices;
        if (!impl_->slotBusyHints[candidate].load(std::memory_order_relaxed)) {
            slot = candidate;
            break;
        }
    }
    if (slot == UINT32_MAX) {
        slot = nextSlotCursor.fetch_add(1, std::memory_order_relaxed) % kMaxVoices;
    } else {
        nextSlotCursor.store((slot + 1u) % kMaxVoices, std::memory_order_relaxed);
    }
    impl_->slotBusyHints[slot].store(true, std::memory_order_relaxed);
    const std::uint32_t gen = std::max(1u, nextGen.fetch_add(1, std::memory_order_relaxed));

    AudioCommand cmd;
    cmd.type = AudioCmdType::Play;
    cmd.clipIndex = sound.id - 1u;
    cmd.voiceSlot = slot;
    cmd.voiceGen = gen;
    cmd.params = params;
    if (!impl_->pushCommand(cmd)) {
        impl_->slotBusyHints[slot].store(false, std::memory_order_release);
        return {};
    }
    return VoiceHandle{slot, gen};
}

void AudioEngine::updateVoice(VoiceHandle voice,
                              float pitch,
                              float volume,
                              float lowPassAlpha) noexcept {
    if (!voice.isValid() || voice.slot >= kMaxVoices) {
        return;
    }
    AudioCommand cmd;
    cmd.type = AudioCmdType::UpdateVoice;
    cmd.voiceSlot = voice.slot;
    cmd.voiceGen = voice.generation;
    cmd.params.pitch = std::clamp(pitch, 0.05f, 8.0f);
    cmd.params.volume = std::clamp(volume, 0.0f, 4.0f);
    cmd.params.lowPassAlpha = (lowPassAlpha >= 0.0f) ? std::clamp(lowPassAlpha, 0.01f, 1.0f) : -1.0f;
    (void)impl_->pushCommand(cmd);
}

void AudioEngine::updateVoiceSpatial3D(VoiceHandle voice,
                                       Vec3 position3D,
                                       float pitch,
                                       float volume) noexcept {
    if (!voice.isValid() || voice.slot >= kMaxVoices) {
        return;
    }
    AudioCommand cmd;
    cmd.type = AudioCmdType::UpdateSpatial3D;
    cmd.voiceSlot = voice.slot;
    cmd.voiceGen = voice.generation;
    cmd.params.spatial3D = true;
    cmd.params.position3D = position3D;
    cmd.params.pitch = std::clamp(pitch, 0.05f, 8.0f);
    cmd.params.volume = std::clamp(volume, 0.0f, 4.0f);
    (void)impl_->pushCommand(cmd);
}

void AudioEngine::stopVoice(VoiceHandle voice) noexcept {
    if (!voice.isValid() || voice.slot >= kMaxVoices) {
        return;
    }
    AudioCommand cmd;
    cmd.type = AudioCmdType::StopVoice;
    cmd.voiceSlot = voice.slot;
    cmd.voiceGen = voice.generation;
    (void)impl_->pushCommand(cmd);
}

void AudioEngine::stopAll() noexcept {
    AudioCommand cmd;
    cmd.type = AudioCmdType::StopAll;
    (void)impl_->pushCommand(cmd);
}

void AudioEngine::setBusVolume(AudioBus bus, float volume) noexcept {
    const auto idx = static_cast<std::size_t>(bus);
    if (idx < static_cast<std::size_t>(AudioBus::Count)) {
        impl_->busVolumes[idx].store(std::clamp(volume, 0.0f, 2.0f), std::memory_order_relaxed);
    }
}

float AudioEngine::busVolume(AudioBus bus) const noexcept {
    const auto idx = static_cast<std::size_t>(bus);
    return (idx < static_cast<std::size_t>(AudioBus::Count))
               ? impl_->busVolumes[idx].load(std::memory_order_relaxed)
               : 0.0f;
}

void AudioEngine::setReverbMix(float wetMix) noexcept {
    impl_->reverbMix.store(wetMix, std::memory_order_relaxed);
}

void AudioEngine::setListenerPosition(Vec2 pos) noexcept {
    impl_->listenerX.store(pos.x, std::memory_order_relaxed);
    impl_->listenerY.store(pos.y, std::memory_order_relaxed);
}

void AudioEngine::setListener3D(Vec3 pos, Vec3 forward, Vec3 up) noexcept {
    const Vec3 fwd = forward.normalized({0.0f, 0.0f, 1.0f});
    const Vec3 right = Vec3::cross(up, fwd).normalized({1.0f, 0.0f, 0.0f});
    impl_->listenerX.store(pos.x, std::memory_order_relaxed);
    impl_->listenerY.store(pos.y, std::memory_order_relaxed);
    impl_->listenerZ.store(pos.z, std::memory_order_relaxed);
    impl_->listenerRightX.store(right.x, std::memory_order_relaxed);
    impl_->listenerRightY.store(right.y, std::memory_order_relaxed);
    impl_->listenerRightZ.store(right.z, std::memory_order_relaxed);
}

void AudioEngine::setStreamCallback(StereoStreamCallback callback, void* userData) noexcept {
    if (callback == nullptr) {
        impl_->streamCallback.store(nullptr, std::memory_order_seq_cst);
        while (impl_->streamInFlight.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        impl_->streamUserData.store(nullptr, std::memory_order_release);
    } else {
        impl_->streamUserData.store(userData, std::memory_order_release);
        impl_->streamCallback.store(callback, std::memory_order_seq_cst);
    }
}

void AudioEngine::mixStereoFrames(float* outInterleavedStereo, std::uint32_t frameCount) noexcept {
    impl_->mix(outInterleavedStereo, frameCount);
}

AudioStats AudioEngine::stats() const noexcept {
    return AudioStats{
        impl_->activeVoiceCount.load(std::memory_order_relaxed),
        impl_->framesMixed.load(std::memory_order_relaxed),
        impl_->underruns.load(std::memory_order_relaxed),
        impl_->outputSampleRate,
        impl_->hardwareActive,
    };
}

} // namespace Matrix::Audio
