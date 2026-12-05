#include "matrix/sound/sound_synth.hpp"

#include "matrix/core/asset_pack.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

namespace Matrix::Sound {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

struct FastRng {
    std::uint32_t state = 0x1337BEEFu;
    explicit FastRng(std::uint32_t seed) noexcept : state(seed != 0u ? seed : 0x9E3779B9u) {}

    std::uint32_t nextU32() noexcept {
        std::uint32_t x = state;
        x ^= x << 13u;
        x ^= x >> 17u;
        x ^= x << 5u;
        state = x;
        return x;
    }

    float next01() noexcept {
        return static_cast<float>(nextU32() & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
    }

    float nextSigned() noexcept {
        return next01() * 2.0f - 1.0f;
    }

    float range(float lo, float hi) noexcept {
        return lo + (hi - lo) * next01();
    }
};

float clampUnit(float v) noexcept {
    return std::clamp(v, -1.0f, 1.0f);
}

float polyBlep(float t, float dt) noexcept {
    if (dt <= 0.0f) return 0.0f;
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.0f;
    }
    if (t > 1.0f - dt) {
        t = (t - 1.0f) / dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}

struct BiquadState {
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f;
    float a1 = 0.0f, a2 = 0.0f;
    float z1 = 0.0f, z2 = 0.0f;

    void configure(FilterType type, float cutoffHz, float q, float gainDb, float sr) noexcept {
        if (type == FilterType::None) {
            b0 = 1.0f; b1 = 0.0f; b2 = 0.0f; a1 = 0.0f; a2 = 0.0f;
            return;
        }
        const float fc = std::clamp(cutoffHz, 20.0f, sr * 0.47f);
        const float safeQ = std::clamp(q, 0.25f, 24.0f);
        const float w0 = kTwoPi * fc / sr;
        const float cosW = std::cos(w0);
        const float sinW = std::sin(w0);
        const float alpha = sinW / (2.0f * safeQ);

        float rb0 = 1.0f, rb1 = 0.0f, rb2 = 0.0f;
        float ra0 = 1.0f, ra1 = 0.0f, ra2 = 0.0f;

        switch (type) {
        case FilterType::LowPass:
            rb0 = (1.0f - cosW) * 0.5f;
            rb1 = 1.0f - cosW;
            rb2 = rb0;
            ra0 = 1.0f + alpha;
            ra1 = -2.0f * cosW;
            ra2 = 1.0f - alpha;
            break;
        case FilterType::HighPass:
            rb0 = (1.0f + cosW) * 0.5f;
            rb1 = -(1.0f + cosW);
            rb2 = rb0;
            ra0 = 1.0f + alpha;
            ra1 = -2.0f * cosW;
            ra2 = 1.0f - alpha;
            break;
        case FilterType::BandPass:
            rb0 = alpha;
            rb1 = 0.0f;
            rb2 = -alpha;
            ra0 = 1.0f + alpha;
            ra1 = -2.0f * cosW;
            ra2 = 1.0f - alpha;
            break;
        case FilterType::Notch:
            rb0 = 1.0f;
            rb1 = -2.0f * cosW;
            rb2 = 1.0f;
            ra0 = 1.0f + alpha;
            ra1 = -2.0f * cosW;
            ra2 = 1.0f - alpha;
            break;
        case FilterType::Peaking: {
            const float a = std::pow(10.0f, gainDb / 40.0f);
            rb0 = 1.0f + alpha * a;
            rb1 = -2.0f * cosW;
            rb2 = 1.0f - alpha * a;
            ra0 = 1.0f + alpha / a;
            ra1 = -2.0f * cosW;
            ra2 = 1.0f - alpha / a;
            break;
        }
        default:
            break;
        }
        const float invA0 = 1.0f / std::max(ra0, 1e-6f);
        b0 = rb0 * invA0;
        b1 = rb1 * invA0;
        b2 = rb2 * invA0;
        a1 = ra1 * invA0;
        a2 = ra2 * invA0;
    }

    float process(float x) noexcept {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        if (!std::isfinite(y)) {
            z1 = 0.0f;
            z2 = 0.0f;
            return 0.0f;
        }
        return y;
    }
};

struct FormantBank {
    std::array<BiquadState, 3> bands{};

    void configure(FormantVowel vowel, float sr) noexcept {
        struct FmtSpec { float f1, f2, f3; float q1, q2, q3; };
        FmtSpec spec{600.0f, 1200.0f, 2500.0f, 6.0f, 8.0f, 10.0f};
        switch (vowel) {
        case FormantVowel::Growl: spec = {280.0f, 720.0f, 1850.0f, 7.0f, 9.0f, 11.0f}; break;
        case FormantVowel::Ah:    spec = {730.0f, 1090.0f, 2440.0f, 7.0f, 9.0f, 11.0f}; break;
        case FormantVowel::Ee:    spec = {270.0f, 2290.0f, 3010.0f, 8.0f, 10.0f, 12.0f}; break;
        case FormantVowel::Oo:    spec = {300.0f, 870.0f, 2240.0f, 7.0f, 9.0f, 11.0f}; break;
        case FormantVowel::Robot: spec = {450.0f, 1380.0f, 2650.0f, 12.0f, 14.0f, 16.0f}; break;
        default: break;
        }
        bands[0].configure(FilterType::BandPass, spec.f1, spec.q1, 0.0f, sr);
        bands[1].configure(FilterType::BandPass, spec.f2, spec.q2, 0.0f, sr);
        bands[2].configure(FilterType::BandPass, spec.f3, spec.q3, 0.0f, sr);
    }

    float process(float x) noexcept {
        return bands[0].process(x) * 1.4f +
               bands[1].process(x) * 1.1f +
               bands[2].process(x) * 0.7f;
    }
};

float evalEnvelope(const EnvelopeDesc& env, float t, float totalDur) noexcept {
    const float atk = std::max(0.0005f, env.attackSeconds);
    const float hold = std::max(0.0f, env.holdSeconds);
    const float dec = std::max(0.001f, env.decaySeconds);
    const float rel = std::max(0.002f, env.releaseSeconds);
    const float sus = std::clamp(env.sustainLevel, 0.0f, 1.0f);

    const float relStart = std::max(atk + hold, totalDur - rel);
    float gain = 0.0f;
    if (t < atk) {
        gain = t / atk;
    } else if (t < atk + hold) {
        gain = 1.0f;
    } else if (t < relStart) {
        const float u = (t - (atk + hold)) / dec;
        gain = sus + (1.0f - sus) * std::exp(-3.2f * u);
    } else if (t < totalDur) {
        const float preU = (relStart - (atk + hold)) / dec;
        const float preVal = (relStart <= atk + hold) ? 1.0f : (sus + (1.0f - sus) * std::exp(-3.2f * preU));
        const float r = std::clamp((t - relStart) / rel, 0.0f, 1.0f);
        gain = preVal * (1.0f - r) * (1.0f - r);
    }
    if (env.punchBoost > 0.0f) {
        gain += env.punchBoost * std::exp(-t * 45.0f);
    }
    return gain;
}

float evalPitchHz(const PitchEnvDesc& p, float t, float totalDur, float masterPitch) noexcept {
    const float u = (totalDur > 1e-6f) ? std::clamp(t / totalDur, 0.0f, 1.0f) : 0.0f;
    const float curvedU = std::pow(u, std::clamp(p.curveExponent, 0.1f, 8.0f));
    float f = p.startHz + (p.endHz - p.startHz) * curvedU + p.slideAccelHzPerSec * t * t * 0.5f;

    if (p.arpeggioStepSeconds > 0.001f && std::abs(p.arpeggioSemitones) > 0.01f) {
        const int stepIdx = static_cast<int>(t / p.arpeggioStepSeconds);
        if (stepIdx > 0) {
            const float semi = p.arpeggioSemitones * static_cast<float>(std::min(stepIdx, 6));
            f *= std::pow(2.0f, semi / 12.0f);
        }
    }
    if (p.vibratoRateHz > 0.0f && std::abs(p.vibratoDepthSemitones) > 0.001f) {
        const float semi = std::sin(kTwoPi * p.vibratoRateHz * t) * p.vibratoDepthSemitones;
        f *= std::pow(2.0f, semi / 12.0f);
    }
    return std::clamp(f * masterPitch, 18.0f, 18000.0f);
}

float applyShaper(ShaperType type, float drive, std::uint32_t crushBits, float x) noexcept {
    const float d = std::max(0.5f, drive);
    switch (type) {
    case ShaperType::None:
        return x;
    case ShaperType::SoftClip:
        return std::tanh(x * d);
    case ShaperType::HardClip:
        return clampUnit(x * d);
    case ShaperType::Overdrive: {
        const float v = x * d;
        return clampUnit(v / (1.0f + std::abs(v) * 0.8f));
    }
    case ShaperType::Foldback: {
        float v = x * d;
        while (v > 1.0f || v < -1.0f) {
            if (v > 1.0f) v = 2.0f - v;
            else if (v < -1.0f) v = -2.0f - v;
        }
        return v;
    }
    case ShaperType::BitCrush: {
        const float levels = static_cast<float>(1u << std::clamp(crushBits, 2u, 16u));
        return std::round(clampUnit(x) * levels) / levels;
    }
    default:
        return x;
    }
}

void synthesizeLayerStereo(const SfxLayerDesc& layer,
                           std::uint32_t sampleRate,
                           std::uint32_t rngSeed,
                           float masterPitch,
                           std::vector<float>& outL,
                           std::vector<float>& outR) {
    const float sr = static_cast<float>(sampleRate);
    const std::uint32_t delaySamples = static_cast<std::uint32_t>(
        std::max(0.0f, layer.startDelaySeconds) * sr);
    const std::uint32_t numSamples = std::max<std::uint32_t>(
        1u, static_cast<std::uint32_t>(std::max(0.01f, layer.durationSeconds) * sr));
    const std::size_t totalNeeded = static_cast<std::size_t>(delaySamples) + numSamples;
    if (outL.size() < totalNeeded) {
        outL.resize(totalNeeded, 0.0f);
        outR.resize(totalNeeded, 0.0f);
    }

    FastRng rng(rngSeed);
    const float pan = std::clamp(layer.pan, -1.0f, 1.0f);
    const float angle = (pan + 1.0f) * 0.25f * kPi;
    const float gainL = std::cos(angle) * layer.gain;
    const float gainR = std::sin(angle) * layer.gain;

    // Noise filter state (Paul Kellet pink noise + brown accumulator)
    float pk0 = 0, pk1 = 0, pk2 = 0, pk3 = 0, pk4 = 0, pk5 = 0, pk6 = 0;
    float brown = 0.0f;

    // Oscillator & FM phases
    float phase = 0.0f;
    float fmMod1Phase = 0.0f;
    float fmMod2Phase = 0.0f;
    float fmFbPrev = 0.0f;
    float ringPhase = 0.0f;

    // Karplus-Strong delay ring buffer
    const float baseFreq = std::max(28.0f, layer.pitch.startHz * masterPitch);
    const std::size_t ksLen = std::clamp<std::size_t>(
        static_cast<std::size_t>(sr / baseFreq), 16u, 8192u);
    std::vector<float> ksRing(ksLen, 0.0f);
    if (layer.waveform == WaveformType::KarplusStrong) {
        for (std::size_t k = 0; k < ksLen; ++k) {
            ksRing[k] = rng.nextSigned();
        }
    }
    std::size_t ksIdx = 0;

    // Modal Resonator Bank (8 modes)
    struct ModalMode {
        float r = 0.999f;
        float w = 0.1f;
        float y1 = 0.0f;
        float y2 = 0.0f;
        float amp = 1.0f;
    };
    std::array<ModalMode, 8> modes{};
    if (layer.waveform == WaveformType::ModalBank) {
        static constexpr std::array<float, 8> kMetalRatios = {1.0f, 1.58f, 2.0f, 2.76f, 3.41f, 4.18f, 5.12f, 6.23f};
        static constexpr std::array<float, 8> kWoodRatios  = {1.0f, 2.12f, 3.45f, 4.92f, 5.70f, 6.40f, 7.20f, 8.10f};
        static constexpr std::array<float, 8> kGlassRatios = {1.0f, 2.32f, 3.87f, 5.45f, 7.12f, 8.91f, 10.6f, 12.2f};
        static constexpr std::array<float, 8> kStoneRatios = {1.0f, 1.39f, 1.87f, 2.41f, 3.05f, 3.88f, 4.77f, 5.65f};
        static constexpr std::array<float, 8> kDrumRatios  = {1.0f, 1.59f, 2.13f, 2.30f, 2.65f, 2.92f, 3.50f, 4.06f};
        static constexpr std::array<float, 8> kBellRatios  = {0.5f, 1.0f, 1.2f, 1.5f, 2.0f, 2.5f, 3.0f, 4.0f};
        static constexpr std::array<float, 8> kCoinRatios  = {1.0f, 1.50f, 2.25f, 3.02f, 4.11f, 5.40f, 6.80f, 8.15f};

        const auto* ratios = &kMetalRatios;
        float baseQTime = 0.35f;
        switch (layer.modalMaterial) {
        case ModalMaterial::Wood:       ratios = &kWoodRatios;  baseQTime = 0.10f; break;
        case ModalMaterial::Metal:      ratios = &kMetalRatios; baseQTime = 0.55f; break;
        case ModalMaterial::Glass:      ratios = &kGlassRatios; baseQTime = 0.65f; break;
        case ModalMaterial::Stone:      ratios = &kStoneRatios; baseQTime = 0.14f; break;
        case ModalMaterial::HollowDrum: ratios = &kDrumRatios;  baseQTime = 0.24f; break;
        case ModalMaterial::Bell:       ratios = &kBellRatios;  baseQTime = 1.20f; break;
        case ModalMaterial::Coin:       ratios = &kCoinRatios;  baseQTime = 0.45f; break;
        }
        const float dampScale = std::max(0.08f, layer.modalDamping);
        for (std::size_t m = 0; m < modes.size(); ++m) {
            const float f = std::clamp(baseFreq * (*ratios)[m], 30.0f, sr * 0.44f);
            const float t60 = (baseQTime * dampScale) / (1.0f + 0.35f * static_cast<float>(m));
            modes[m].r = std::exp(-6.907755f / std::max(20.0f, t60 * sr));
            modes[m].w = kTwoPi * f / sr;
            const float tilt = std::pow(layer.modalBrightness, static_cast<float>(m) * 0.45f);
            modes[m].amp = 0.45f * tilt;
        }
    }

    // Granular active grains (up to 16 concurrent grains)
    struct Grain {
        bool active = false;
        float pos = 0.0f;
        float durSamples = 1200.0f;
        float phase = 0.0f;
        float dt = 0.01f;
        float panL = 0.707f;
        float panR = 0.707f;
        float noiseWeight = 0.5f;
        float amp = 1.0f;
    };
    std::array<Grain, 16> grains{};
    float nextGrainCountdown = 0.0f;

    BiquadState biquad;
    FormantBank formant;
    if (layer.filter.formant != FormantVowel::None) {
        formant.configure(layer.filter.formant, sr);
    }

    std::uint32_t holdCounter = 0u;
    float heldL = 0.0f;
    float heldR = 0.0f;
    const std::uint32_t ds = std::max(1u, layer.downsampleFactor);

    for (std::uint32_t i = 0; i < numSamples; ++i) {
        const float t = static_cast<float>(i) / sr;
        const float u = static_cast<float>(i) / static_cast<float>(numSamples);
        const float env = evalEnvelope(layer.envelope, t, layer.durationSeconds);
        const float freq = evalPitchHz(layer.pitch, t, layer.durationSeconds, masterPitch);
        const float dt = freq / sr;

        float sampleL = 0.0f;
        float sampleR = 0.0f;
        bool sampleAlreadyStereo = false;

        switch (layer.waveform) {
        case WaveformType::Sine:
            sampleL = std::sin(kTwoPi * phase);
            break;
        case WaveformType::Square: {
            float v = (phase < 0.5f) ? 1.0f : -1.0f;
            v += polyBlep(phase, dt);
            v -= polyBlep(std::fmod(phase + 0.5f, 1.0f), dt);
            sampleL = v;
            break;
        }
        case WaveformType::Pulse: {
            const float duty = std::clamp(layer.dutyCycle + layer.dutySweep * t, 0.04f, 0.96f);
            float v = (phase < duty) ? 1.0f : -1.0f;
            v += polyBlep(phase, dt);
            v -= polyBlep(std::fmod(phase + (1.0f - duty), 1.0f), dt);
            sampleL = v;
            break;
        }
        case WaveformType::Triangle: {
            sampleL = 1.0f - 4.0f * std::abs(std::round(phase - 0.25f) - (phase - 0.25f));
            break;
        }
        case WaveformType::Sawtooth: {
            float v = 2.0f * phase - 1.0f;
            v -= polyBlep(phase, dt);
            sampleL = v;
            break;
        }
        case WaveformType::WhiteNoise:
            sampleL = rng.nextSigned();
            break;
        case WaveformType::PinkNoise: {
            const float w = rng.nextSigned();
            pk0 = 0.99886f * pk0 + w * 0.0555179f;
            pk1 = 0.99332f * pk1 + w * 0.0750759f;
            pk2 = 0.96900f * pk2 + w * 0.1538520f;
            pk3 = 0.86650f * pk3 + w * 0.3104856f;
            pk4 = 0.55000f * pk4 + w * 0.5329522f;
            pk5 = -0.7616f * pk5 - w * 0.0168980f;
            sampleL = (pk0 + pk1 + pk2 + pk3 + pk4 + pk5 + pk6 + w * 0.5362f) * 0.13f;
            pk6 = w * 0.115926f;
            break;
        }
        case WaveformType::BrownNoise: {
            brown = std::clamp(brown + rng.nextSigned() * 0.045f, -1.0f, 1.0f);
            sampleL = brown;
            break;
        }
        case WaveformType::CrackleNoise: {
            const float roll = rng.next01();
            sampleL = (roll > 0.985f) ? rng.nextSigned() * 1.4f : (rng.nextSigned() * 0.06f);
            break;
        }
        case WaveformType::FM4Op: {
            const float mEnv = std::exp(-t / std::max(0.015f, layer.fm.modDecaySeconds));
            fmMod2Phase = std::fmod(fmMod2Phase + dt * layer.fm.mod2Ratio, 1.0f);
            const float op2 = std::sin(kTwoPi * fmMod2Phase) * layer.fm.mod2Index * mEnv;
            fmMod1Phase = std::fmod(fmMod1Phase + dt * layer.fm.modRatio, 1.0f);
            const float op1 = std::sin(kTwoPi * fmMod1Phase + op2 + fmFbPrev * layer.fm.feedback) *
                              layer.fm.modIndex * mEnv;
            const float car = std::sin(kTwoPi * phase + op1);
            fmFbPrev = car;
            sampleL = car;
            break;
        }
        case WaveformType::KarplusStrong: {
            const std::size_t nextIdx = (ksIdx + 1u) % ksLen;
            const float filtered = 0.496f * (ksRing[ksIdx] + ksRing[nextIdx]);
            ksRing[ksIdx] = filtered;
            sampleL = filtered;
            ksIdx = nextIdx;
            break;
        }
        case WaveformType::ModalBank: {
            float excite = 0.0f;
            if (t < 0.008f) {
                excite = (1.0f - t / 0.008f) * (0.65f + 0.35f * rng.nextSigned());
            }
            float modalSum = 0.0f;
            for (auto& m : modes) {
                const float y0 = 2.0f * m.r * std::cos(m.w) * m.y1 - m.r * m.r * m.y2 + excite * m.amp;
                m.y2 = m.y1;
                m.y1 = y0;
                modalSum += y0;
            }
            sampleL = modalSum * 0.5f;
            break;
        }
        case WaveformType::GranularCloud: {
            sampleAlreadyStereo = true;
            nextGrainCountdown -= 1.0f;
            if (nextGrainCountdown <= 0.0f) {
                const float density = std::max(4.0f, layer.granular.densityHz);
                nextGrainCountdown = (sr / density) * rng.range(0.55f, 1.45f);
                for (auto& g : grains) {
                    if (!g.active) {
                        g.active = true;
                        g.pos = 0.0f;
                        g.durSamples = std::max(64.0f, (layer.granular.grainDurationMs * 0.001f) * sr * rng.range(0.75f, 1.25f));
                        const float pitchMul = std::pow(2.0f, rng.nextSigned() * layer.granular.pitchScatter);
                        g.dt = std::clamp((freq * pitchMul) / sr, 0.0005f, 0.45f);
                        g.phase = rng.next01();
                        const float gp = std::clamp(pan + rng.nextSigned() * layer.granular.stereoSpread, -1.0f, 1.0f);
                        const float ga = (gp + 1.0f) * 0.25f * kPi;
                        g.panL = std::cos(ga);
                        g.panR = std::sin(ga);
                        g.noiseWeight = layer.granular.noiseExcitation ? rng.range(0.35f, 0.85f) : 0.1f;
                        g.amp = rng.range(0.45f, 0.95f);
                        break;
                    }
                }
            }
            float accL = 0.0f;
            float accR = 0.0f;
            for (auto& g : grains) {
                if (!g.active) continue;
                const float gu = g.pos / g.durSamples;
                const float hann = 0.5f * (1.0f - std::cos(kTwoPi * gu));
                const float tone = std::sin(kTwoPi * g.phase);
                const float n = rng.nextSigned();
                const float gs = ((1.0f - g.noiseWeight) * tone + g.noiseWeight * n) * hann * g.amp;
                accL += gs * g.panL;
                accR += gs * g.panR;
                g.phase = std::fmod(g.phase + g.dt, 1.0f);
                g.pos += 1.0f;
                if (g.pos >= g.durSamples) {
                    g.active = false;
                }
            }
            sampleL = accL * 0.45f;
            sampleR = accR * 0.45f;
            break;
        }
        }

        phase = std::fmod(phase + dt, 1.0f);

        if (!sampleAlreadyStereo) {
            sampleR = sampleL;
        }

        if (layer.ringModHz > 0.5f) {
            ringPhase = std::fmod(ringPhase + (layer.ringModHz * masterPitch) / sr, 1.0f);
            const float rm = std::sin(kTwoPi * ringPhase);
            sampleL *= rm;
            if (sampleAlreadyStereo) {
                sampleR *= rm;
            } else {
                sampleR = sampleL;
            }
        }

        if (layer.filter.type != FilterType::None) {
            if ((i & 31u) == 0u || i == 0u) {
                float fc = layer.filter.cutoffHz + (layer.filter.endCutoffHz - layer.filter.cutoffHz) * u;
                if (layer.filter.lfoRateHz > 0.0f && std::abs(layer.filter.lfoDepthHz) > 0.5f) {
                    fc += std::sin(kTwoPi * layer.filter.lfoRateHz * t) * layer.filter.lfoDepthHz;
                }
                biquad.configure(layer.filter.type, fc * masterPitch, layer.filter.q, layer.filter.gainDb, sr);
            }
            sampleL = biquad.process(sampleL);
            if (!sampleAlreadyStereo) {
                sampleR = sampleL;
            }
        }

        if (layer.filter.formant != FormantVowel::None) {
            sampleL = formant.process(sampleL);
            if (!sampleAlreadyStereo) {
                sampleR = sampleL;
            }
        }

        sampleL = applyShaper(layer.shaper, layer.shaperDrive, layer.crushBits, sampleL);
        if (sampleAlreadyStereo) {
            sampleR = applyShaper(layer.shaper, layer.shaperDrive, layer.crushBits, sampleR);
        } else {
            sampleR = sampleL;
        }

        if (ds > 1u) {
            if ((holdCounter % ds) == 0u) {
                heldL = sampleL;
                heldR = sampleR;
            }
            sampleL = heldL;
            sampleR = heldR;
            ++holdCounter;
        }

        sampleL *= env;
        sampleR *= env;

        const std::size_t dstIdx = static_cast<std::size_t>(delaySamples) + i;
        if (sampleAlreadyStereo) {
            outL[dstIdx] += sampleL * layer.gain;
            outR[dstIdx] += sampleR * layer.gain;
        } else {
            outL[dstIdx] += sampleL * gainL;
            outR[dstIdx] += sampleR * gainR;
        }
    }
}

void applyMasterFx(const MasterFxDesc& fx,
                   std::uint32_t sampleRate,
                   std::vector<float>& bufL,
                   std::vector<float>& bufR) {
    const float sr = static_cast<float>(sampleRate);
    if (bufL.empty()) return;

    // 1. Optional Phaser (all-pass modulated feedback)
    if (fx.phaserOffsetMs > 0.01f || std::abs(fx.phaserSweepMsPerSec) > 0.01f) {
        constexpr std::size_t kPhaserLen = 2048;
        std::vector<float> pBufL(kPhaserLen, 0.0f);
        std::vector<float> pBufR(kPhaserLen, 0.0f);
        std::size_t pPos = 0;
        for (std::size_t i = 0; i < bufL.size(); ++i) {
            const float t = static_cast<float>(i) / sr;
            const float ms = std::clamp(fx.phaserOffsetMs + fx.phaserSweepMsPerSec * t, 0.2f, 35.0f);
            const std::size_t d = std::clamp<std::size_t>(
                static_cast<std::size_t>(ms * 0.001f * sr), 1u, kPhaserLen - 1u);
            const std::size_t rd = (pPos + kPhaserLen - d) % kPhaserLen;
            pBufL[pPos] = bufL[i];
            pBufR[pPos] = bufR[i];
            bufL[i] = (bufL[i] + pBufL[rd]) * 0.72f;
            bufR[i] = (bufR[i] - pBufR[rd]) * 0.72f;
            pPos = (pPos + 1u) % kPhaserLen;
        }
    }

    // 2. Stereo Chorus
    if (fx.chorusMix > 0.005f) {
        const std::size_t maxBuf = 4096;
        std::vector<float> cL(maxBuf, 0.0f);
        std::vector<float> cR(maxBuf, 0.0f);
        std::size_t cPos = 0;
        const float mix = std::clamp(fx.chorusMix, 0.0f, 1.0f);
        for (std::size_t i = 0; i < bufL.size(); ++i) {
            const float t = static_cast<float>(i) / sr;
            const float modL = 0.012f + fx.chorusDepthMs * 0.001f * (0.5f + 0.5f * std::sin(kTwoPi * fx.chorusRateHz * t));
            const float modR = 0.012f + fx.chorusDepthMs * 0.001f * (0.5f + 0.5f * std::cos(kTwoPi * fx.chorusRateHz * t));
            const std::size_t dL = std::clamp<std::size_t>(static_cast<std::size_t>(modL * sr), 1u, maxBuf - 1u);
            const std::size_t dR = std::clamp<std::size_t>(static_cast<std::size_t>(modR * sr), 1u, maxBuf - 1u);
            cL[cPos] = bufL[i];
            cR[cPos] = bufR[i];
            const float wetL = cL[(cPos + maxBuf - dL) % maxBuf];
            const float wetR = cR[(cPos + maxBuf - dR) % maxBuf];
            bufL[i] = bufL[i] * (1.0f - mix * 0.5f) + wetL * mix * 0.5f;
            bufR[i] = bufR[i] * (1.0f - mix * 0.5f) + wetR * mix * 0.5f;
            cPos = (cPos + 1u) % maxBuf;
        }
    }

    // Add tail room if Delay or Reverb enabled
    std::size_t extraTail = 0;
    if (fx.delayMix > 0.005f && fx.delaySeconds > 0.005f) {
        extraTail = std::max(extraTail, static_cast<std::size_t>(sr * fx.delaySeconds * 2.5f));
    }
    if (fx.reverbMix > 0.005f) {
        extraTail = std::max(extraTail, static_cast<std::size_t>(sr * (0.35f + fx.reverbRoomSize * 0.65f)));
    }
    extraTail = std::min<std::size_t>(extraTail, sampleRate * 2u);
    if (extraTail > 0u) {
        bufL.resize(bufL.size() + extraTail, 0.0f);
        bufR.resize(bufR.size() + extraTail, 0.0f);
    }

    // 3. Stereo Ping-Pong Delay
    if (fx.delayMix > 0.005f && fx.delaySeconds > 0.005f) {
        const std::size_t dSamps = std::clamp<std::size_t>(
            static_cast<std::size_t>(fx.delaySeconds * sr), 16u, sampleRate * 2u);
        std::vector<float> dL(dSamps, 0.0f);
        std::vector<float> dR(dSamps, 0.0f);
        std::size_t idx = 0;
        const float fb = std::clamp(fx.delayFeedback, 0.0f, 0.88f);
        const float cross = std::clamp(fx.delayCrossPan, 0.0f, 1.0f);
        const float mix = std::clamp(fx.delayMix, 0.0f, 1.0f);
        for (std::size_t i = 0; i < bufL.size(); ++i) {
            const float tapL = dL[idx];
            const float tapR = dR[idx];
            const float fbL = tapL * (1.0f - cross) + tapR * cross;
            const float fbR = tapR * (1.0f - cross) + tapL * cross;
            dL[idx] = bufL[i] + fbL * fb;
            dR[idx] = bufR[i] + fbR * fb;
            bufL[i] += tapL * mix;
            bufR[i] += tapR * mix;
            idx = (idx + 1u) % dSamps;
        }
    }

    // 4. Schroeder-Freeverb Algorithmic Stereo Reverb (8 parallel combs + 4 series allpasses)
    if (fx.reverbMix > 0.005f) {
        static constexpr std::array<std::uint32_t, 8> kCombTunings = {
            1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617
        };
        static constexpr std::array<std::uint32_t, 4> kAllpassTunings = {
            556, 441, 341, 225
        };
        const float scale = sr / 44100.0f;
        const float roomFb = std::clamp(0.70f + fx.reverbRoomSize * 0.25f, 0.5f, 0.94f);
        const float damp = std::clamp(fx.reverbDamping * 0.55f, 0.05f, 0.55f);
        const float wet = std::clamp(fx.reverbMix, 0.0f, 1.0f);

        struct Comb {
            std::vector<float> buf;
            std::size_t idx = 0;
            float filterStore = 0.0f;
            float tick(float input, float feedback, float d) noexcept {
                const float out = buf[idx];
                filterStore = out * (1.0f - d) + filterStore * d;
                buf[idx] = input + filterStore * feedback;
                idx = (idx + 1u) % buf.size();
                return out;
            }
        };
        struct Allpass {
            std::vector<float> buf;
            std::size_t idx = 0;
            float tick(float input) noexcept {
                const float bufout = buf[idx];
                const float out = -input + bufout;
                buf[idx] = input + bufout * 0.5f;
                idx = (idx + 1u) % buf.size();
                return out;
            }
        };

        std::array<Comb, 8> combsL{}, combsR{};
        std::array<Allpass, 4> apsL{}, apsR{};
        for (std::size_t c = 0; c < 8; ++c) {
            combsL[c].buf.assign(std::max<std::size_t>(32u, static_cast<std::size_t>(static_cast<float>(kCombTunings[c]) * scale)), 0.0f);
            combsR[c].buf.assign(std::max<std::size_t>(32u, static_cast<std::size_t>(static_cast<float>(kCombTunings[c] + 23u) * scale)), 0.0f);
        }
        for (std::size_t a = 0; a < 4; ++a) {
            apsL[a].buf.assign(std::max<std::size_t>(16u, static_cast<std::size_t>(static_cast<float>(kAllpassTunings[a]) * scale)), 0.0f);
            apsR[a].buf.assign(std::max<std::size_t>(16u, static_cast<std::size_t>(static_cast<float>(kAllpassTunings[a] + 23u) * scale)), 0.0f);
        }

        for (std::size_t i = 0; i < bufL.size(); ++i) {
            const float monoIn = (bufL[i] + bufR[i]) * 0.025f;
            float rL = 0.0f, rR = 0.0f;
            for (std::size_t c = 0; c < 8; ++c) {
                rL += combsL[c].tick(monoIn, roomFb, damp);
                rR += combsR[c].tick(monoIn, roomFb, damp);
            }
            for (std::size_t a = 0; a < 4; ++a) {
                rL = apsL[a].tick(rL);
                rR = apsR[a].tick(rR);
            }
            bufL[i] = bufL[i] * (1.0f - wet * 0.4f) + rL * wet;
            bufR[i] = bufR[i] * (1.0f - wet * 0.4f) + rR * wet;
        }
    }

    // 5. Gain, Peak Normalization, Soft Limiter & De-click tail fade
    float maxPeak = 0.0f;
    for (std::size_t i = 0; i < bufL.size(); ++i) {
        bufL[i] *= fx.masterGain;
        bufR[i] *= fx.masterGain;
        maxPeak = std::max(maxPeak, std::max(std::abs(bufL[i]), std::abs(bufR[i])));
    }
    if (fx.normalizePeak && maxPeak > 1e-4f) {
        const float target = std::clamp(fx.normalizeTarget, 0.05f, 0.99f);
        const float normScale = target / maxPeak;
        for (std::size_t i = 0; i < bufL.size(); ++i) {
            bufL[i] *= normScale;
            bufR[i] *= normScale;
        }
    }
    const std::size_t fadeLen = std::min<std::size_t>(bufL.size(), 96u);
    for (std::size_t i = 0; i < fadeLen; ++i) {
        const float g = static_cast<float>(i) / static_cast<float>(fadeLen);
        bufL[bufL.size() - 1u - i] *= g;
        bufR[bufR.size() - 1u - i] *= g;
    }
    if (fx.softLimit) {
        for (std::size_t i = 0; i < bufL.size(); ++i) {
            bufL[i] = clampUnit(std::tanh(bufL[i] * 1.15f));
            bufR[i] = clampUnit(std::tanh(bufR[i] * 1.15f));
        }
    }
}

void writeU16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
}

void writeU32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 16u) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 24u) & 0xFFu));
}

bool equalsIgnoreCase(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        char ca = a[i];
        char cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb - 'A' + 'a');
        if (ca != cb) return false;
    }
    return true;
}

} // namespace

const char* SoundSynth::presetName(SfxPreset preset) noexcept {
    switch (preset) {
    case SfxPreset::UiClick:       return "UiClick";
    case SfxPreset::UiHover:       return "UiHover";
    case SfxPreset::UiConfirm:     return "UiConfirm";
    case SfxPreset::UiError:       return "UiError";
    case SfxPreset::Coin:          return "Coin";
    case SfxPreset::Powerup:       return "Powerup";
    case SfxPreset::Jump:          return "Jump";
    case SfxPreset::Laser:         return "Laser";
    case SfxPreset::Teleport:      return "Teleport";
    case SfxPreset::Explosion:     return "Explosion";
    case SfxPreset::Gunshot:       return "Gunshot";
    case SfxPreset::RifleShot:     return "RifleShot";
    case SfxPreset::SwordSlash:    return "SwordSlash";
    case SfxPreset::ShieldHit:     return "ShieldHit";
    case SfxPreset::HitHurt:       return "HitHurt";
    case SfxPreset::PlasmaCharge:  return "PlasmaCharge";
    case SfxPreset::MagicCast:     return "MagicCast";
    case SfxPreset::FootstepGrass: return "FootstepGrass";
    case SfxPreset::FootstepStone: return "FootstepStone";
    case SfxPreset::FootstepWood:  return "FootstepWood";
    case SfxPreset::WoodImpact:    return "WoodImpact";
    case SfxPreset::MetalClang:    return "MetalClang";
    case SfxPreset::GlassShatter:  return "GlassShatter";
    case SfxPreset::Splash:        return "Splash";
    case SfxPreset::Whoosh:        return "Whoosh";
    case SfxPreset::WindLoop:      return "WindLoop";
    case SfxPreset::FireCrackle:   return "FireCrackle";
    case SfxPreset::RainLoop:      return "RainLoop";
    case SfxPreset::Thunder:       return "Thunder";
    case SfxPreset::MonsterGrowl:  return "MonsterGrowl";
    case SfxPreset::EngineIdle:    return "EngineIdle";
    default:                       return "Unknown";
    }
}

bool SoundSynth::parsePresetName(std::string_view name, SfxPreset& outPreset) noexcept {
    const std::uint16_t count = static_cast<std::uint16_t>(SfxPreset::Count);
    for (std::uint16_t i = 0; i < count; ++i) {
        const auto p = static_cast<SfxPreset>(i);
        if (equalsIgnoreCase(name, presetName(p))) {
            outPreset = p;
            return true;
        }
    }
    return false;
}

std::vector<SfxPreset> SoundSynth::allPresets() {
    const std::uint16_t count = static_cast<std::uint16_t>(SfxPreset::Count);
    std::vector<SfxPreset> list;
    list.reserve(count);
    for (std::uint16_t i = 0; i < count; ++i) {
        list.push_back(static_cast<SfxPreset>(i));
    }
    return list;
}

SfxRecipe SoundSynth::makePresetRecipe(SfxPreset preset, std::uint32_t seed) {
    SfxRecipe rec;
    rec.name = presetName(preset);
    rec.seed = seed;
    rec.sampleRate = kDefaultSampleRate;

    switch (preset) {
    case SfxPreset::UiClick: {
        SfxLayerDesc l;
        l.name = "ClickPop";
        l.waveform = WaveformType::Triangle;
        l.durationSeconds = 0.055f;
        l.envelope = {0.001f, 0.025f, 0.05f, 0.005f, 0.025f, 0.3f};
        l.pitch.startHz = 1280.0f;
        l.pitch.endHz = 420.0f;
        l.pitch.curveExponent = 0.5f;
        l.filter = {FilterType::HighPass, 260.0f, 260.0f, 0.8f, 0.0f, 0.0f, 0.0f, FormantVowel::None};
        rec.layers.push_back(l);
        break;
    }
    case SfxPreset::UiHover: {
        SfxLayerDesc l;
        l.name = "SoftTick";
        l.waveform = WaveformType::Sine;
        l.durationSeconds = 0.04f;
        l.envelope = {0.002f, 0.018f, 0.0f, 0.002f, 0.018f, 0.0f};
        l.pitch.startHz = 820.0f;
        l.pitch.endHz = 960.0f;
        rec.layers.push_back(l);
        rec.master.normalizeTarget = 0.55f;
        break;
    }
    case SfxPreset::UiConfirm: {
        SfxLayerDesc l;
        l.name = "Chime";
        l.waveform = WaveformType::FM4Op;
        l.durationSeconds = 0.28f;
        l.envelope = {0.003f, 0.12f, 0.25f, 0.04f, 0.12f, 0.0f};
        l.pitch.startHz = 523.25f;
        l.pitch.endHz = 523.25f;
        l.pitch.arpeggioSemitones = 4.0f;
        l.pitch.arpeggioStepSeconds = 0.075f;
        l.fm = {2.0f, 1.1f, 0.12f, 3.0f, 0.3f, 0.05f};
        rec.layers.push_back(l);
        rec.master.reverbMix = 0.18f;
        break;
    }
    case SfxPreset::UiError: {
        SfxLayerDesc l;
        l.name = "Buzzer";
        l.waveform = WaveformType::Sawtooth;
        l.durationSeconds = 0.26f;
        l.envelope = {0.003f, 0.09f, 0.5f, 0.08f, 0.08f, 0.0f};
        l.pitch.startHz = 185.0f;
        l.pitch.endHz = 138.0f;
        l.pitch.arpeggioSemitones = -3.0f;
        l.pitch.arpeggioStepSeconds = 0.09f;
        l.filter = {FilterType::LowPass, 1400.0f, 650.0f, 2.2f, 0.0f, 0.0f, 0.0f, FormantVowel::None};
        rec.layers.push_back(l);
        break;
    }
    case SfxPreset::Coin: {
        SfxLayerDesc l;
        l.name = "ArcadeCoin";
        l.waveform = WaveformType::Pulse;
        l.dutyCycle = 0.45f;
        l.durationSeconds = 0.38f;
        l.envelope = {0.002f, 0.15f, 0.25f, 0.06f, 0.16f, 0.0f};
        l.pitch.startHz = 987.77f;
        l.pitch.endHz = 987.77f;
        l.pitch.arpeggioSemitones = 5.0f;
        l.pitch.arpeggioStepSeconds = 0.075f;
        SfxLayerDesc shine;
        shine.name = "MetalRing";
        shine.waveform = WaveformType::ModalBank;
        shine.modalMaterial = ModalMaterial::Coin;
        shine.durationSeconds = 0.42f;
        shine.gain = 0.38f;
        shine.pitch.startHz = 1318.5f;
        shine.pitch.endHz = 1318.5f;
        rec.layers = {l, shine};
        rec.master.reverbMix = 0.15f;
        break;
    }
    case SfxPreset::Powerup: {
        SfxLayerDesc l;
        l.name = "PowerRise";
        l.waveform = WaveformType::Sawtooth;
        l.durationSeconds = 0.55f;
        l.envelope = {0.01f, 0.20f, 0.7f, 0.15f, 0.18f, 0.0f};
        l.pitch.startHz = 280.0f;
        l.pitch.endHz = 1120.0f;
        l.pitch.arpeggioSemitones = 3.0f;
        l.pitch.arpeggioStepSeconds = 0.065f;
        l.filter = {FilterType::LowPass, 900.0f, 5200.0f, 2.8f, 0.0f, 0.0f, 0.0f, FormantVowel::None};
        rec.layers.push_back(l);
        rec.master.chorusMix = 0.35f;
        rec.master.reverbMix = 0.22f;
        break;
    }
    case SfxPreset::Jump: {
        SfxLayerDesc l;
        l.name = "WhooshJump";
        l.waveform = WaveformType::Square;
        l.durationSeconds = 0.24f;
        l.envelope = {0.004f, 0.10f, 0.4f, 0.03f, 0.10f, 0.0f};
        l.pitch.startHz = 210.0f;
        l.pitch.endHz = 640.0f;
        l.pitch.curveExponent = 0.65f;
        l.filter = {FilterType::LowPass, 2600.0f, 4800.0f, 1.4f, 0.0f, 0.0f, 0.0f, FormantVowel::None};
        rec.layers.push_back(l);
        break;
    }
    case SfxPreset::Laser: {
        SfxLayerDesc l;
        l.name = "LaserBeam";
        l.waveform = WaveformType::Sawtooth;
        l.durationSeconds = 0.28f;
        l.envelope = {0.002f, 0.14f, 0.15f, 0.02f, 0.10f, 0.2f};
        l.pitch.startHz = 1650.0f;
        l.pitch.endHz = 160.0f;
        l.pitch.curveExponent = 0.45f;
        l.shaper = ShaperType::Overdrive;
        l.shaperDrive = 2.6f;
        l.filter = {FilterType::BandPass, 3200.0f, 450.0f, 3.0f, 0.0f, 0.0f, 0.0f, FormantVowel::None};
        rec.layers.push_back(l);
        rec.master.delaySeconds = 0.055f;
        rec.master.delayMix = 0.22f;
        break;
    }
    case SfxPreset::Teleport: {
        SfxLayerDesc l;
        l.name = "PhaseWarp";
        l.waveform = WaveformType::FM4Op;
        l.durationSeconds = 0.72f;
        l.envelope = {0.04f, 0.28f, 0.6f, 0.15f, 0.25f, 0.0f};
        l.pitch.startHz = 240.0f;
        l.pitch.endHz = 1480.0f;
        l.pitch.vibratoRateHz = 22.0f;
        l.pitch.vibratoDepthSemitones = 3.5f;
        l.fm = {1.5f, 5.2f, 0.55f, 4.0f, 2.1f, 0.3f};
        rec.layers.push_back(l);
        rec.master.phaserOffsetMs = 4.0f;
        rec.master.phaserSweepMsPerSec = 24.0f;
        rec.master.reverbMix = 0.42f;
        break;
    }
    case SfxPreset::Explosion: {
        SfxLayerDesc sub;
        sub.name = "SubBoom";
        sub.waveform = WaveformType::Sine;
        sub.durationSeconds = 0.85f;
        sub.gain = 1.0f;
        sub.envelope = {0.002f, 0.35f, 0.15f, 0.04f, 0.42f, 0.8f};
        sub.pitch.startHz = 135.0f;
        sub.pitch.endHz = 28.0f;
        sub.pitch.curveExponent = 0.35f;
        sub.shaper = ShaperType::SoftClip;
        sub.shaperDrive = 2.8f;

        SfxLayerDesc roar;
        roar.name = "BlastNoise";
        roar.waveform = WaveformType::PinkNoise;
        roar.durationSeconds = 1.25f;
        roar.gain = 0.95f;
        roar.envelope = {0.004f, 0.55f, 0.22f, 0.08f, 0.55f, 0.5f};
        roar.filter = {FilterType::LowPass, 4400.0f, 190.0f, 1.8f, 0.0f, 0.0f, 0.0f, FormantVowel::None};
        roar.shaper = ShaperType::Overdrive;
        roar.shaperDrive = 2.4f;

        SfxLayerDesc debris;
        debris.name = "DebrisTail";
        debris.waveform = WaveformType::CrackleNoise;
        debris.startDelaySeconds = 0.04f;
        debris.durationSeconds = 1.1f;
        debris.gain = 0.45f;
        debris.envelope = {0.02f, 0.45f, 0.2f, 0.1f, 0.5f, 0.0f};
        debris.filter = {FilterType::BandPass, 1400.0f, 600.0f, 1.2f, 0.0f, 0.0f, 0.0f, FormantVowel::None};

        rec.layers = {sub, roar, debris};
        rec.master.reverbRoomSize = 0.78f;
        rec.master.reverbMix = 0.28f;
        break;
    }
    case SfxPreset::Gunshot: {
        SfxLayerDesc punch;
        punch.name = "TransientPunch";
        punch.waveform = WaveformType::Triangle;
        punch.durationSeconds = 0.09f;
        punch.gain = 0.9f;
        punch.envelope = {0.001f, 0.04f, 0.05f, 0.002f, 0.045f, 1.0f};
        punch.pitch.startHz = 380.0f;
        punch.pitch.endHz = 55.0f;
        punch.pitch.curveExponent = 0.35f;

        SfxLayerDesc crack;
        crack.name = "PowderCrack";
        crack.waveform = WaveformType::WhiteNoise;
        crack.durationSeconds = 0.32f;
        crack.gain = 0.95f;
        crack.envelope = {0.001f, 0.10f, 0.1f, 0.005f, 0.20f, 0.7f};
        crack.filter = {FilterType::LowPass, 7800.0f, 450.0f, 1.3f, 0.0f, 0.0f, 0.0f, FormantVowel::None};
        crack.shaper = ShaperType::HardClip;
        crack.shaperDrive = 2.2f;

        rec.layers = {punch, crack};
        rec.master.reverbRoomSize = 0.65f;
        rec.master.reverbMix = 0.22f;
        break;
    }
    case SfxPreset::RifleShot: {
        rec = makePresetRecipe(SfxPreset::Gunshot, seed);
        rec.name = "RifleShot";
        rec.layers[0].pitch.startHz = 540.0f;
        rec.layers[1].durationSeconds = 0.45f;
        rec.layers[1].filter.cutoffHz = 9800.0f;
        rec.master.delaySeconds = 0.09f;
        rec.master.delayFeedback = 0.25f;
        rec.master.delayMix = 0.20f;
        rec.master.reverbRoomSize = 0.82f;
        rec.master.reverbMix = 0.30f;
        break;
    }
    case SfxPreset::SwordSlash: {
        SfxLayerDesc air;
        air.name = "BladeWhoosh";
        air.waveform = WaveformType::PinkNoise;
        air.durationSeconds = 0.24f;
        air.envelope = {0.025f, 0.08f, 0.3f, 0.02f, 0.11f, 0.0f};
        air.filter = {FilterType::BandPass, 480.0f, 3200.0f, 3.8f, 0.0f, 0.0f, 0.0f, FormantVowel::None};

        SfxLayerDesc steel;
        steel.name = "SteelShing";
        steel.waveform = WaveformType::ModalBank;
        steel.modalMaterial = ModalMaterial::Metal;
        steel.startDelaySeconds = 0.02f;
        steel.durationSeconds = 0.34f;
        steel.gain = 0.42f;
        steel.pitch.startHz = 940.0f;
        steel.pitch.endHz = 940.0f;

        rec.layers = {air, steel};
        rec.master.reverbMix = 0.16f;
        break;
    }
    case SfxPreset::ShieldHit: {
        SfxLayerDesc clang;
        clang.name = "ShieldResonance";
        clang.waveform = WaveformType::ModalBank;
        clang.modalMaterial = ModalMaterial::Metal;
        clang.modalBrightness = 0.85f;
        clang.modalDamping = 1.4f;
        clang.durationSeconds = 0.48f;
        clang.pitch.startHz = 360.0f;
        clang.pitch.endHz = 360.0f;

        SfxLayerDesc thud;
        thud.name = "ImpactThud";
        thud.waveform = WaveformType::Sine;
        thud.durationSeconds = 0.14f;
        thud.gain = 0.7f;
        thud.envelope = {0.001f, 0.06f, 0.05f, 0.01f, 0.07f, 0.6f};
        thud.pitch.startHz = 190.0f;
        thud.pitch.endHz = 52.0f;
        rec.layers = {clang, thud};
        rec.master.reverbMix = 0.24f;
        break;
    }
    case SfxPreset::HitHurt: {
        SfxLayerDesc l;
        l.name = "CrunchHit";
        l.waveform = WaveformType::Sawtooth;
        l.durationSeconds = 0.22f;
        l.envelope = {0.002f, 0.09f, 0.1f, 0.01f, 0.11f, 0.4f};
        l.pitch.startHz = 320.0f;
        l.pitch.endHz = 72.0f;
        l.shaper = ShaperType::BitCrush;
        l.crushBits = 5;
        l.downsampleFactor = 4;
        rec.layers.push_back(l);
        break;
    }
    case SfxPreset::PlasmaCharge: {
        SfxLayerDesc l;
        l.name = "PlasmaCore";
        l.waveform = WaveformType::FM4Op;
        l.durationSeconds = 0.9f;
        l.envelope = {0.25f, 0.25f, 0.85f, 0.25f, 0.15f, 0.0f};
        l.pitch.startHz = 110.0f;
        l.pitch.endHz = 880.0f;
        l.pitch.curveExponent = 1.8f;
        l.fm = {2.0f, 4.2f, 0.9f, 5.0f, 1.5f, 0.35f};
        l.filter = {FilterType::BandPass, 350.0f, 3600.0f, 3.2f, 0.0f, 9.0f, 220.0f, FormantVowel::None};
        rec.layers.push_back(l);
        rec.master.chorusMix = 0.45f;
        rec.master.reverbMix = 0.32f;
        break;
    }
    case SfxPreset::MagicCast: {
        SfxLayerDesc shimmer;
        shimmer.name = "SparkleCloud";
        shimmer.waveform = WaveformType::GranularCloud;
        shimmer.durationSeconds = 0.85f;
        shimmer.gain = 0.9f;
        shimmer.envelope = {0.06f, 0.25f, 0.55f, 0.15f, 0.38f, 0.0f};
        shimmer.pitch.startHz = 740.0f;
        shimmer.pitch.endHz = 1240.0f;
        shimmer.granular = {42.0f, 55.0f, 0.55f, 0.85f, false};

        SfxLayerDesc bell;
        bell.name = "ArcaneBell";
        bell.waveform = WaveformType::ModalBank;
        bell.modalMaterial = ModalMaterial::Bell;
        bell.durationSeconds = 0.9f;
        bell.gain = 0.55f;
        bell.pitch.startHz = 587.3f;
        bell.pitch.endHz = 587.3f;

        rec.layers = {shimmer, bell};
        rec.master.reverbRoomSize = 0.82f;
        rec.master.reverbMix = 0.42f;
        break;
    }
    case SfxPreset::FootstepGrass: {
        SfxLayerDesc rustle;
        rustle.name = "GrassCrunch";
        rustle.waveform = WaveformType::GranularCloud;
        rustle.durationSeconds = 0.16f;
        rustle.envelope = {0.008f, 0.06f, 0.2f, 0.02f, 0.07f, 0.0f};
        rustle.granular = {18.0f, 95.0f, 0.3f, 0.35f, true};
        rustle.filter = {FilterType::BandPass, 2600.0f, 1800.0f, 1.3f, 0.0f, 0.0f, 0.0f, FormantVowel::None};
        rec.layers.push_back(rustle);
        break;
    }
    case SfxPreset::FootstepStone: {
        SfxLayerDesc tap;
        tap.name = "StoneTap";
        tap.waveform = WaveformType::ModalBank;
        tap.modalMaterial = ModalMaterial::Stone;
        tap.modalDamping = 0.9f;
        tap.durationSeconds = 0.12f;
        tap.pitch.startHz = 280.0f;
        tap.pitch.endHz = 280.0f;

        SfxLayerDesc grit;
        grit.name = "Grit";
        grit.waveform = WaveformType::PinkNoise;
        grit.durationSeconds = 0.08f;
        grit.gain = 0.35f;
        grit.envelope = {0.002f, 0.03f, 0.0f, 0.005f, 0.04f, 0.0f};
        grit.filter = {FilterType::BandPass, 1900.0f, 1400.0f, 1.5f, 0.0f, 0.0f, 0.0f, FormantVowel::None};
        rec.layers = {tap, grit};
        rec.master.reverbMix = 0.14f;
        break;
    }
    case SfxPreset::FootstepWood: {
        SfxLayerDesc thump;
        thump.name = "WoodStep";
        thump.waveform = WaveformType::ModalBank;
        thump.modalMaterial = ModalMaterial::Wood;
        thump.durationSeconds = 0.14f;
        thump.pitch.startHz = 165.0f;
        thump.pitch.endHz = 165.0f;
        rec.layers.push_back(thump);
        rec.master.reverbMix = 0.15f;
        break;
    }
    case SfxPreset::WoodImpact: {
        SfxLayerDesc l;
        l.name = "WoodKnock";
        l.waveform = WaveformType::ModalBank;
        l.modalMaterial = ModalMaterial::Wood;
        l.modalDamping = 1.3f;
        l.durationSeconds = 0.25f;
        l.pitch.startHz = 210.0f;
        l.pitch.endHz = 210.0f;
        rec.layers.push_back(l);
        rec.master.reverbMix = 0.18f;
        break;
    }
    case SfxPreset::MetalClang: {
        SfxLayerDesc l;
        l.name = "AnvilClang";
        l.waveform = WaveformType::ModalBank;
        l.modalMaterial = ModalMaterial::Metal;
        l.modalBrightness = 0.9f;
        l.modalDamping = 1.8f;
        l.durationSeconds = 0.95f;
        l.pitch.startHz = 420.0f;
        l.pitch.endHz = 420.0f;
        rec.layers.push_back(l);
        rec.master.reverbMix = 0.25f;
        break;
    }
    case SfxPreset::GlassShatter: {
        SfxLayerDesc glass;
        glass.name = "GlassTinkle";
        glass.waveform = WaveformType::ModalBank;
        glass.modalMaterial = ModalMaterial::Glass;
        glass.modalBrightness = 0.95f;
        glass.durationSeconds = 0.55f;
        glass.pitch.startHz = 1150.0f;
        glass.pitch.endHz = 1150.0f;

        SfxLayerDesc shards;
        shards.name = "ShardsScatter";
        shards.waveform = WaveformType::GranularCloud;
        shards.startDelaySeconds = 0.03f;
        shards.durationSeconds = 0.72f;
        shards.gain = 0.75f;
        shards.pitch.startHz = 2800.0f;
        shards.pitch.endHz = 2200.0f;
        shards.granular = {20.0f, 80.0f, 0.7f, 0.9f, true};
        shards.filter = {FilterType::HighPass, 2100.0f, 2100.0f, 0.9f, 0.0f, 0.0f, 0.0f, FormantVowel::None};
        rec.layers = {glass, shards};
        rec.master.reverbMix = 0.28f;
        break;
    }
    case SfxPreset::Splash: {
        SfxLayerDesc plop;
        plop.name = "WaterPlop";
        plop.waveform = WaveformType::Sine;
        plop.durationSeconds = 0.15f;
        plop.gain = 0.6f;
        plop.envelope = {0.003f, 0.05f, 0.1f, 0.01f, 0.08f, 0.0f};
        plop.pitch.startHz = 220.0f;
        plop.pitch.endHz = 620.0f;

        SfxLayerDesc spray;
        spray.name = "FoamSpray";
        spray.waveform = WaveformType::PinkNoise;
        spray.durationSeconds = 0.58f;
        spray.gain = 0.9f;
        spray.envelope = {0.01f, 0.22f, 0.2f, 0.05f, 0.30f, 0.0f};
        spray.filter = {FilterType::BandPass, 1800.0f, 750.0f, 1.4f, 0.0f, 12.0f, 380.0f, FormantVowel::None};
        rec.layers = {plop, spray};
        rec.master.reverbMix = 0.25f;
        break;
    }
    case SfxPreset::Whoosh: {
        SfxLayerDesc l;
        l.name = "AirSweep";
        l.waveform = WaveformType::PinkNoise;
        l.durationSeconds = 0.36f;
        l.envelope = {0.10f, 0.10f, 0.5f, 0.04f, 0.12f, 0.0f};
        l.filter = {FilterType::BandPass, 260.0f, 2200.0f, 2.5f, 0.0f, 0.0f, 0.0f, FormantVowel::None};
        rec.layers.push_back(l);
        rec.master.reverbMix = 0.18f;
        break;
    }
    case SfxPreset::WindLoop: {
        SfxLayerDesc l;
        l.name = "HowlingWind";
        l.waveform = WaveformType::PinkNoise;
        l.durationSeconds = 1.6f;
        l.envelope = {0.12f, 0.3f, 0.85f, 0.9f, 0.28f, 0.0f};
        l.filter = {FilterType::BandPass, 420.0f, 520.0f, 3.2f, 0.0f, 0.65f, 220.0f, FormantVowel::None};
        rec.layers.push_back(l);
        rec.master.reverbMix = 0.22f;
        break;
    }
    case SfxPreset::FireCrackle: {
        SfxLayerDesc roar;
        roar.name = "FlameBody";
        roar.waveform = WaveformType::BrownNoise;
        roar.durationSeconds = 1.2f;
        roar.gain = 0.7f;
        roar.envelope = {0.06f, 0.2f, 0.9f, 0.8f, 0.14f, 0.0f};
        roar.filter = {FilterType::BandPass, 340.0f, 340.0f, 1.1f, 0.0f, 0.0f, 0.0f, FormantVowel::None};

        SfxLayerDesc pops;
        pops.name = "EmberPops";
        pops.waveform = WaveformType::CrackleNoise;
        pops.durationSeconds = 1.2f;
        pops.gain = 0.85f;
        pops.envelope = {0.02f, 0.1f, 0.9f, 0.95f, 0.12f, 0.0f};
        pops.filter = {FilterType::HighPass, 1100.0f, 1100.0f, 0.8f, 0.0f, 0.0f, 0.0f, FormantVowel::None};
        rec.layers = {roar, pops};
        break;
    }
    case SfxPreset::RainLoop: {
        SfxLayerDesc hiss;
        hiss.name = "RainWash";
        hiss.waveform = WaveformType::PinkNoise;
        hiss.durationSeconds = 1.4f;
        hiss.gain = 0.65f;
        hiss.envelope = {0.08f, 0.2f, 0.9f, 1.0f, 0.12f, 0.0f};
        hiss.filter = {FilterType::HighPass, 1400.0f, 1400.0f, 0.7f, 0.0f, 0.0f, 0.0f, FormantVowel::None};

        SfxLayerDesc drops;
        drops.name = "RainDrops";
        drops.waveform = WaveformType::GranularCloud;
        drops.durationSeconds = 1.4f;
        drops.gain = 0.6f;
        drops.pitch.startHz = 1800.0f;
        drops.pitch.endHz = 1800.0f;
        drops.granular = {14.0f, 85.0f, 0.55f, 0.9f, true};
        rec.layers = {hiss, drops};
        break;
    }
    case SfxPreset::Thunder: {
        SfxLayerDesc crack;
        crack.name = "LightningCrack";
        crack.waveform = WaveformType::WhiteNoise;
        crack.durationSeconds = 0.45f;
        crack.gain = 0.85f;
        crack.envelope = {0.002f, 0.18f, 0.15f, 0.05f, 0.20f, 0.8f};
        crack.filter = {FilterType::BandPass, 1800.0f, 450.0f, 1.2f, 0.0f, 0.0f, 0.0f, FormantVowel::None};

        SfxLayerDesc rumble;
        rumble.name = "DeepRumble";
        rumble.waveform = WaveformType::BrownNoise;
        rumble.startDelaySeconds = 0.06f;
        rumble.durationSeconds = 1.75f;
        rumble.gain = 1.0f;
        rumble.envelope = {0.08f, 0.65f, 0.35f, 0.25f, 0.75f, 0.0f};
        rumble.filter = {FilterType::LowPass, 280.0f, 85.0f, 1.8f, 0.0f, 0.0f, 0.0f, FormantVowel::None};
        rumble.shaper = ShaperType::SoftClip;
        rumble.shaperDrive = 2.6f;

        rec.layers = {crack, rumble};
        rec.master.reverbRoomSize = 0.92f;
        rec.master.reverbMix = 0.45f;
        break;
    }
    case SfxPreset::MonsterGrowl: {
        SfxLayerDesc throat;
        throat.name = "VocalRoar";
        throat.waveform = WaveformType::Sawtooth;
        throat.durationSeconds = 0.85f;
        throat.gain = 0.95f;
        throat.envelope = {0.05f, 0.25f, 0.75f, 0.22f, 0.32f, 0.0f};
        throat.pitch.startHz = 95.0f;
        throat.pitch.endHz = 54.0f;
        throat.pitch.vibratoRateHz = 28.0f;
        throat.pitch.vibratoDepthSemitones = 1.6f;
        throat.filter = {FilterType::None, 1200.0f, 1200.0f, 1.0f, 0.0f, 0.0f, 0.0f, FormantVowel::Growl};
        throat.shaper = ShaperType::Overdrive;
        throat.shaperDrive = 3.2f;

        SfxLayerDesc breath;
        breath.name = "SnarlBreath";
        breath.waveform = WaveformType::PinkNoise;
        breath.durationSeconds = 0.8f;
        breath.gain = 0.45f;
        breath.envelope = {0.06f, 0.25f, 0.5f, 0.15f, 0.32f, 0.0f};
        breath.filter = {FilterType::BandPass, 950.0f, 450.0f, 2.0f, 0.0f, 0.0f, 0.0f, FormantVowel::None};

        rec.layers = {throat, breath};
        rec.master.reverbRoomSize = 0.62f;
        rec.master.reverbMix = 0.22f;
        break;
    }
    case SfxPreset::EngineIdle: {
        SfxLayerDesc piston;
        piston.name = "PistonChug";
        piston.waveform = WaveformType::Sawtooth;
        piston.durationSeconds = 1.0f;
        piston.gain = 0.85f;
        piston.envelope = {0.04f, 0.1f, 0.95f, 0.8f, 0.06f, 0.0f};
        piston.pitch.startHz = 56.0f;
        piston.pitch.endHz = 56.0f;
        piston.pitch.vibratoRateHz = 14.0f;
        piston.pitch.vibratoDepthSemitones = 0.4f;
        piston.filter = {FilterType::LowPass, 480.0f, 480.0f, 2.2f, 0.0f, 0.0f, 0.0f, FormantVowel::None};
        piston.shaper = ShaperType::SoftClip;
        piston.shaperDrive = 2.4f;
        rec.layers.push_back(piston);
        break;
    }
    default:
        return makePresetRecipe(SfxPreset::UiClick, seed);
    }

    return rec;
}

SfxRecipe SoundSynth::mutateRecipe(const SfxRecipe& base,
                                    std::uint32_t seed,
                                    float amount) {
    SfxRecipe out = base;
    out.seed = seed;
    const float amt = std::clamp(amount, 0.0f, 1.0f);
    if (amt <= 1e-5f) {
        return out;
    }
    FastRng rng(seed);
    auto jitter = [&](float val, float minVal, float maxVal) {
        const float factor = 1.0f + rng.nextSigned() * amt;
        return std::clamp(val * factor, minVal, maxVal);
    };

    for (auto& layer : out.layers) {
        layer.pitch.startHz = jitter(layer.pitch.startHz, 22.0f, 12000.0f);
        layer.pitch.endHz = jitter(layer.pitch.endHz, 22.0f, 12000.0f);
        layer.durationSeconds = jitter(layer.durationSeconds, 0.02f, 4.0f);
        layer.envelope.attackSeconds = jitter(layer.envelope.attackSeconds, 0.001f, 1.0f);
        layer.envelope.decaySeconds = jitter(layer.envelope.decaySeconds, 0.01f, 2.0f);
        layer.filter.cutoffHz = jitter(layer.filter.cutoffHz, 60.0f, 14000.0f);
        layer.filter.endCutoffHz = jitter(layer.filter.endCutoffHz, 60.0f, 14000.0f);
        layer.fm.modIndex = jitter(layer.fm.modIndex, 0.0f, 12.0f);
        layer.pan = std::clamp(layer.pan + rng.nextSigned() * amt * 0.35f, -1.0f, 1.0f);
    }
    return out;
}

Audio::SoundClip SoundSynth::synthesize(const SfxRecipe& recipe) {
    const std::uint32_t sr = std::clamp(recipe.sampleRate, 8000u, 96000u);
    const float masterPitch = std::clamp(recipe.master.pitchMultiplier, 0.25f, 4.0f);

    std::vector<float> mixL;
    std::vector<float> mixR;

    const std::size_t layerLimit = std::min<std::size_t>(recipe.layers.size(), kMaxSfxLayers);
    for (std::size_t i = 0; i < layerLimit; ++i) {
        if (!recipe.layers[i].enabled) {
            continue;
        }
        const std::uint32_t layerSeed = recipe.seed ^ static_cast<std::uint32_t>(i * 0x9E3779B9u + 1u);
        synthesizeLayerStereo(recipe.layers[i], sr, layerSeed, masterPitch, mixL, mixR);
    }

    if (mixL.empty()) {
        mixL.assign(sr / 10u, 0.0f);
        mixR.assign(sr / 10u, 0.0f);
    }

    applyMasterFx(recipe.master, sr, mixL, mixR);

    Audio::SoundClip clip;
    clip.sampleRate = sr;
    if (recipe.master.stereoOutput) {
        clip.channels = 2u;
        clip.samples.resize(mixL.size() * 2u);
        for (std::size_t i = 0; i < mixL.size(); ++i) {
            clip.samples[i * 2u + 0u] = mixL[i];
            clip.samples[i * 2u + 1u] = mixR[i];
        }
    } else {
        clip.channels = 1u;
        clip.samples.resize(mixL.size());
        for (std::size_t i = 0; i < mixL.size(); ++i) {
            clip.samples[i] = 0.5f * (mixL[i] + mixR[i]);
        }
    }
    return clip;
}

Audio::SoundClip SoundSynth::synthesizePreset(SfxPreset preset,
                                              std::uint32_t seed,
                                              float variation,
                                              float pitchScale) {
    SfxRecipe rec = makePresetRecipe(preset, seed);
    if (variation > 1e-5f) {
        rec = mutateRecipe(rec, seed, variation);
    }
    rec.master.pitchMultiplier = std::clamp(pitchScale, 0.25f, 4.0f);
    return synthesize(rec);
}

std::string SoundSynth::serializeRecipeToText(const SfxRecipe& recipe) {
    std::ostringstream ss;
    ss << "CREST_SFX 1\n";
    ss << "name=" << recipe.name << "\n";
    ss << "seed=" << recipe.seed << "\n";
    ss << "sampleRate=" << recipe.sampleRate << "\n";
    ss << "master=" << (recipe.master.stereoOutput ? 1 : 0) << ","
       << recipe.master.masterGain << ","
       << recipe.master.phaserOffsetMs << ","
       << recipe.master.phaserSweepMsPerSec << ","
       << recipe.master.delaySeconds << ","
       << recipe.master.delayFeedback << ","
       << recipe.master.delayMix << ","
       << recipe.master.delayCrossPan << ","
       << recipe.master.reverbRoomSize << ","
       << recipe.master.reverbDamping << ","
       << recipe.master.reverbMix << ","
       << recipe.master.chorusMix << ","
       << recipe.master.chorusRateHz << ","
       << recipe.master.chorusDepthMs << ","
       << recipe.master.pitchMultiplier << ","
       << (recipe.master.normalizePeak ? 1 : 0) << ","
       << recipe.master.normalizeTarget << ","
       << (recipe.master.softLimit ? 1 : 0) << "\n";

    for (const auto& l : recipe.layers) {
        ss << "layer="
           << l.name << "|"
           << (l.enabled ? 1 : 0) << ","
           << static_cast<unsigned>(l.waveform) << ","
           << static_cast<unsigned>(l.modalMaterial) << ","
           << l.modalBrightness << ","
           << l.modalDamping << ","
           << l.startDelaySeconds << ","
           << l.durationSeconds << ","
           << l.gain << ","
           << l.pan << ","
           << l.dutyCycle << ","
           << l.dutySweep << ","
           << l.ringModHz << ","
           << l.envelope.attackSeconds << ","
           << l.envelope.decaySeconds << ","
           << l.envelope.sustainLevel << ","
           << l.envelope.holdSeconds << ","
           << l.envelope.releaseSeconds << ","
           << l.envelope.punchBoost << ","
           << l.pitch.startHz << ","
           << l.pitch.endHz << ","
           << l.pitch.slideAccelHzPerSec << ","
           << l.pitch.curveExponent << ","
           << l.pitch.vibratoRateHz << ","
           << l.pitch.vibratoDepthSemitones << ","
           << l.pitch.arpeggioSemitones << ","
           << l.pitch.arpeggioStepSeconds << ","
           << l.fm.modRatio << ","
           << l.fm.modIndex << ","
           << l.fm.modDecaySeconds << ","
           << l.fm.mod2Ratio << ","
           << l.fm.mod2Index << ","
           << l.fm.feedback << ","
           << l.granular.grainDurationMs << ","
           << l.granular.densityHz << ","
           << l.granular.pitchScatter << ","
           << l.granular.stereoSpread << ","
           << (l.granular.noiseExcitation ? 1 : 0) << ","
           << static_cast<unsigned>(l.filter.type) << ","
           << l.filter.cutoffHz << ","
           << l.filter.endCutoffHz << ","
           << l.filter.q << ","
           << l.filter.gainDb << ","
           << l.filter.lfoRateHz << ","
           << l.filter.lfoDepthHz << ","
           << static_cast<unsigned>(l.filter.formant) << ","
           << static_cast<unsigned>(l.shaper) << ","
           << l.shaperDrive << ","
           << l.crushBits << ","
           << l.downsampleFactor << "\n";
    }
    return ss.str();
}

Result<SfxRecipe> SoundSynth::deserializeRecipeFromText(std::string_view text) {
    if (text.empty() || text.find("CREST_SFX") == std::string_view::npos) {
        return Result<SfxRecipe>::err(ErrorCode::InvalidArgument, "Invalid CREST_SFX header");
    }
    SfxRecipe rec;
    std::istringstream is{std::string(text)};
    std::string line;
    while (std::getline(is, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line.rfind("CREST_SFX", 0) == 0) continue;

        auto readCsvFloats = [](const std::string& csv, std::vector<double>& vals) {
            vals.clear();
            const char* p = csv.c_str();
            char* endPtr = nullptr;
            while (p != nullptr && *p != '\0') {
                vals.push_back(std::strtod(p, &endPtr));
                if (endPtr == p) break;
                p = (*endPtr == ',') ? (endPtr + 1) : endPtr;
            }
        };

        if (line.rfind("name=", 0) == 0) {
            rec.name = line.substr(5);
        } else if (line.rfind("seed=", 0) == 0) {
            rec.seed = static_cast<std::uint32_t>(std::strtoul(line.c_str() + 5, nullptr, 10));
        } else if (line.rfind("sampleRate=", 0) == 0) {
            rec.sampleRate = static_cast<std::uint32_t>(std::strtoul(line.c_str() + 11, nullptr, 10));
        } else if (line.rfind("master=", 0) == 0) {
            std::vector<double> v;
            readCsvFloats(line.substr(7), v);
            if (v.size() >= 18) {
                rec.master.stereoOutput = (v[0] != 0.0);
                rec.master.masterGain = static_cast<float>(v[1]);
                rec.master.phaserOffsetMs = static_cast<float>(v[2]);
                rec.master.phaserSweepMsPerSec = static_cast<float>(v[3]);
                rec.master.delaySeconds = static_cast<float>(v[4]);
                rec.master.delayFeedback = static_cast<float>(v[5]);
                rec.master.delayMix = static_cast<float>(v[6]);
                rec.master.delayCrossPan = static_cast<float>(v[7]);
                rec.master.reverbRoomSize = static_cast<float>(v[8]);
                rec.master.reverbDamping = static_cast<float>(v[9]);
                rec.master.reverbMix = static_cast<float>(v[10]);
                rec.master.chorusMix = static_cast<float>(v[11]);
                rec.master.chorusRateHz = static_cast<float>(v[12]);
                rec.master.chorusDepthMs = static_cast<float>(v[13]);
                rec.master.pitchMultiplier = static_cast<float>(v[14]);
                rec.master.normalizePeak = (v[15] != 0.0);
                rec.master.normalizeTarget = static_cast<float>(v[16]);
                rec.master.softLimit = (v[17] != 0.0);
            }
        } else if (line.rfind("layer=", 0) == 0) {
            const auto bar = line.find('|', 6);
            if (bar == std::string::npos) continue;
            SfxLayerDesc l;
            l.name = line.substr(6, bar - 6);
            std::vector<double> v;
            readCsvFloats(line.substr(bar + 1), v);
            if (v.size() < 49) continue;
            std::size_t k = 0;
            l.enabled = (v[k++] != 0.0);
            l.waveform = static_cast<WaveformType>(std::clamp<unsigned>(static_cast<unsigned>(v[k++]), 0u, 12u));
            l.modalMaterial = static_cast<ModalMaterial>(std::clamp<unsigned>(static_cast<unsigned>(v[k++]), 0u, 6u));
            l.modalBrightness = static_cast<float>(v[k++]);
            l.modalDamping = static_cast<float>(v[k++]);
            l.startDelaySeconds = static_cast<float>(v[k++]);
            l.durationSeconds = static_cast<float>(v[k++]);
            l.gain = static_cast<float>(v[k++]);
            l.pan = static_cast<float>(v[k++]);
            l.dutyCycle = static_cast<float>(v[k++]);
            l.dutySweep = static_cast<float>(v[k++]);
            l.ringModHz = static_cast<float>(v[k++]);
            l.envelope.attackSeconds = static_cast<float>(v[k++]);
            l.envelope.decaySeconds = static_cast<float>(v[k++]);
            l.envelope.sustainLevel = static_cast<float>(v[k++]);
            l.envelope.holdSeconds = static_cast<float>(v[k++]);
            l.envelope.releaseSeconds = static_cast<float>(v[k++]);
            l.envelope.punchBoost = static_cast<float>(v[k++]);
            l.pitch.startHz = static_cast<float>(v[k++]);
            l.pitch.endHz = static_cast<float>(v[k++]);
            l.pitch.slideAccelHzPerSec = static_cast<float>(v[k++]);
            l.pitch.curveExponent = static_cast<float>(v[k++]);
            l.pitch.vibratoRateHz = static_cast<float>(v[k++]);
            l.pitch.vibratoDepthSemitones = static_cast<float>(v[k++]);
            l.pitch.arpeggioSemitones = static_cast<float>(v[k++]);
            l.pitch.arpeggioStepSeconds = static_cast<float>(v[k++]);
            l.fm.modRatio = static_cast<float>(v[k++]);
            l.fm.modIndex = static_cast<float>(v[k++]);
            l.fm.modDecaySeconds = static_cast<float>(v[k++]);
            l.fm.mod2Ratio = static_cast<float>(v[k++]);
            l.fm.mod2Index = static_cast<float>(v[k++]);
            l.fm.feedback = static_cast<float>(v[k++]);
            l.granular.grainDurationMs = static_cast<float>(v[k++]);
            l.granular.densityHz = static_cast<float>(v[k++]);
            l.granular.pitchScatter = static_cast<float>(v[k++]);
            l.granular.stereoSpread = static_cast<float>(v[k++]);
            l.granular.noiseExcitation = (v[k++] != 0.0);
            l.filter.type = static_cast<FilterType>(std::clamp<unsigned>(static_cast<unsigned>(v[k++]), 0u, 5u));
            l.filter.cutoffHz = static_cast<float>(v[k++]);
            l.filter.endCutoffHz = static_cast<float>(v[k++]);
            l.filter.q = static_cast<float>(v[k++]);
            l.filter.gainDb = static_cast<float>(v[k++]);
            l.filter.lfoRateHz = static_cast<float>(v[k++]);
            l.filter.lfoDepthHz = static_cast<float>(v[k++]);
            l.filter.formant = static_cast<FormantVowel>(std::clamp<unsigned>(static_cast<unsigned>(v[k++]), 0u, 5u));
            l.shaper = static_cast<ShaperType>(std::clamp<unsigned>(static_cast<unsigned>(v[k++]), 0u, 5u));
            l.shaperDrive = static_cast<float>(v[k++]);
            l.crushBits = static_cast<std::uint32_t>(std::max(1.0, v[k++]));
            l.downsampleFactor = static_cast<std::uint32_t>(std::max(1.0, v[k++]));
            rec.layers.push_back(std::move(l));
        }
    }
    return Result<SfxRecipe>::ok(std::move(rec));
}

Result<void> SoundSynth::saveRecipeFile(const std::string& path, const SfxRecipe& recipe) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return Result<void>::err(ErrorCode::IoFailure, "Failed to open recipe file for writing: " + path);
    }
    const std::string text = serializeRecipeToText(recipe);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!out.good()) {
        return Result<void>::err(ErrorCode::IoFailure, "Failed writing recipe file: " + path);
    }
    return Result<void>::ok();
}

Result<SfxRecipe> SoundSynth::loadRecipeFile(const std::string& path) {
    auto bytes = AssetVFS::readFile(path);
    if (!bytes) {
        return Result<SfxRecipe>::err(bytes.error());
    }
    const std::string_view sv(reinterpret_cast<const char*>(bytes.value().data()), bytes.value().size());
    return deserializeRecipeFromText(sv);
}

Result<void> SoundSynth::exportWavFile(const std::string& path,
                                       const Audio::SoundClip& clip,
                                       bool float32) {
    if (clip.samples.empty() || clip.channels == 0u || clip.sampleRate == 0u) {
        return Result<void>::err(ErrorCode::InvalidArgument, "Cannot export empty SoundClip");
    }
    const std::uint16_t ch = static_cast<std::uint16_t>(std::clamp(clip.channels, 1u, 2u));
    const std::uint16_t bits = float32 ? 32u : 16u;
    const std::uint16_t fmtTag = float32 ? 3u : 1u;
    const std::uint16_t blockAlign = static_cast<std::uint16_t>(ch * (bits / 8u));
    const std::uint32_t byteRate = clip.sampleRate * blockAlign;
    const std::uint32_t dataBytes = static_cast<std::uint32_t>(clip.samples.size() * (bits / 8u));

    std::vector<std::uint8_t> wav;
    wav.reserve(44u + dataBytes);

    // RIFF header
    wav.push_back('R'); wav.push_back('I'); wav.push_back('F'); wav.push_back('F');
    writeU32(wav, 36u + dataBytes);
    wav.push_back('W'); wav.push_back('A'); wav.push_back('V'); wav.push_back('E');

    // fmt chunk
    wav.push_back('f'); wav.push_back('m'); wav.push_back('t'); wav.push_back(' ');
    writeU32(wav, 16u);
    writeU16(wav, fmtTag);
    writeU16(wav, ch);
    writeU32(wav, clip.sampleRate);
    writeU32(wav, byteRate);
    writeU16(wav, blockAlign);
    writeU16(wav, bits);

    // data chunk
    wav.push_back('d'); wav.push_back('a'); wav.push_back('t'); wav.push_back('a');
    writeU32(wav, dataBytes);

    if (float32) {
        const std::size_t off = wav.size();
        wav.resize(off + dataBytes);
        std::memcpy(wav.data() + off, clip.samples.data(), dataBytes);
    } else {
        for (float s : clip.samples) {
            const float c = clampUnit(s);
            const std::int32_t pcm = static_cast<std::int32_t>(std::round(c * 32767.0f));
            const std::uint16_t u = static_cast<std::uint16_t>(
                static_cast<std::int16_t>(std::clamp(pcm, -32768, 32767)));
            writeU16(wav, u);
        }
    }

    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return Result<void>::err(ErrorCode::IoFailure, "Failed to open WAV path for write: " + path);
    }
    out.write(reinterpret_cast<const char*>(wav.data()), static_cast<std::streamsize>(wav.size()));
    if (!out.good()) {
        return Result<void>::err(ErrorCode::IoFailure, "Failed writing WAV data: " + path);
    }
    return Result<void>::ok();
}

std::vector<float> SoundSynth::computeWaveformPeaks(const Audio::SoundClip& clip,
                                                    std::uint32_t bucketCount) {
    const std::uint32_t buckets = std::clamp(bucketCount, 1u, 1024u);
    std::vector<float> peaks(buckets, 0.0f);
    if (clip.samples.empty() || clip.channels == 0u) {
        return peaks;
    }
    const std::size_t totalFrames = clip.samples.size() / clip.channels;
    if (totalFrames == 0u) {
        return peaks;
    }
    for (std::uint32_t b = 0; b < buckets; ++b) {
        const std::size_t startF = (static_cast<std::size_t>(b) * totalFrames) / buckets;
        const std::size_t endF = std::max(startF + 1u, (static_cast<std::size_t>(b + 1u) * totalFrames) / buckets);
        float p = 0.0f;
        for (std::size_t f = startF; f < endF && f < totalFrames; ++f) {
            for (std::uint32_t c = 0; c < clip.channels; ++c) {
                p = std::max(p, std::abs(clip.samples[f * clip.channels + c]));
            }
        }
        peaks[b] = std::clamp(p, 0.0f, 1.0f);
    }
    return peaks;
}

} // namespace Matrix::Sound
