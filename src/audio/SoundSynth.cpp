#include "audio/SoundSynth.hpp"
#include "core/Math.hpp"
#include <algorithm>
#include <cmath>
namespace sos {
namespace {
struct Rng {
    std::uint64_t s;
    float nextSigned() {
        s = s * 6364136223846793005ull + 1442695040888963407ull;
        std::uint32_t hi = std::uint32_t(s >> 32);
        return float(double(hi) / 2147483648.0 - 1.0);
    }
};

struct PinkState {
    float b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;
    float next(Rng &rng) {
        float w = rng.nextSigned();
        b0 = 0.99886f * b0 + w * 0.0555179f;
        b1 = 0.99332f * b1 + w * 0.0750759f;
        b2 = 0.96900f * b2 + w * 0.1538520f;
        b3 = 0.86650f * b3 + w * 0.3104856f;
        b4 = 0.55000f * b4 + w * 0.5329522f;
        b5 = -0.7616f * b5 - w * 0.0168980f;
        float out = (b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362f) * 0.18f;
        b6 = w * 0.115926f;
        return std::clamp(out, -1.f, 1.f);
    }
};

float sampleWave(WaveShape shape, double phase01, Rng &rng, PinkState &pink) {
    double p = phase01 - std::floor(phase01);
    switch (shape) {
    case WaveShape::Sine:
        return float(std::sin(p * 2. * pi));
    case WaveShape::Triangle:
        return float(p < .5 ? (4. * p - 1.) : (3. - 4. * p));
    case WaveShape::Saw:
        return float(2. * p - 1.);
    case WaveShape::Square:
        return p < .5 ? 1.f : -1.f;
    case WaveShape::WhiteNoise:
        return rng.nextSigned();
    case WaveShape::PinkNoise:
        return pink.next(rng);
    }
    return 0.f;
}

float evalEnvelope(float t, float duration, const Envelope &env) {
    float a = std::max(0.f, env.attack);
    float d = std::max(0.f, env.decay);
    float r = std::clamp(env.release, 0.f, duration);
    float s = std::clamp(env.sustain, 0.f, 1.f);
    float releaseStart = std::max(0.f, duration - r);

    float level = s;
    if (a > 1e-6f && t < a)
        level = t / a;
    else if (d > 1e-6f && t < a + d)
        level = 1.f + (s - 1.f) * ((t - a) / d);

    if (r > 1e-6f && t > releaseStart)
        level *= std::clamp((duration - t) / r, 0.f, 1.f);
    return std::clamp(level, 0.f, 1.f);
}
} // namespace

AudioClipPtr SoundSynth::tone(float freqHz, float durationSec, WaveShape shape, Envelope env,
                              float amplitude, std::uint32_t sampleRate, std::uint64_t seed) {
    return sweep(freqHz, freqHz, durationSec, shape, env, amplitude, sampleRate, seed);
}

AudioClipPtr SoundSynth::sweep(float startHz, float endHz, float durationSec, WaveShape shape,
                               Envelope env, float amplitude, std::uint32_t sampleRate,
                               std::uint64_t seed) {
    durationSec = std::max(0.005f, durationSec);
    sampleRate = std::max(8000u, sampleRate);
    const std::size_t n = std::size_t(std::ceil(double(durationSec) * double(sampleRate)));
    auto clip = std::make_shared<AudioClip>();
    clip->sampleRate = sampleRate;
    clip->channels = 1;
    clip->samples.resize(n);

    Rng rng{seed ^ 0x9e3779b97f4a7c15ull};
    PinkState pink;
    double phase = 0.;
    const double invSr = 1. / double(sampleRate);
    for (std::size_t i = 0; i < n; ++i) {
        float t = float(double(i) * invSr);
        float u = std::clamp(t / durationSec, 0.f, 1.f);
        double hz = double(startHz) + (double(endHz) - double(startHz)) * double(u);
        phase += hz * invSr;
        float e = evalEnvelope(t, durationSec, env);
        clip->samples[i] =
            std::clamp(sampleWave(shape, phase, rng, pink) * e * amplitude, -1.f, 1.f);
    }
    return clip;
}

AudioClipPtr SoundSynth::chime(std::span<const float> freqsHz, float durationSec, float amplitude,
                               std::uint32_t sampleRate) {
    durationSec = std::max(0.02f, durationSec);
    sampleRate = std::max(8000u, sampleRate);
    const std::size_t n = std::size_t(std::ceil(double(durationSec) * double(sampleRate)));
    auto clip = std::make_shared<AudioClip>();
    clip->sampleRate = sampleRate;
    clip->channels = 1;
    clip->samples.resize(n, 0.f);
    if (freqsHz.empty())
        return clip;

    const double invSr = 1. / double(sampleRate);
    const float norm = amplitude / float(freqsHz.size());
    for (std::size_t i = 0; i < n; ++i) {
        double t = double(i) * invSr;
        float env = float(std::min(1., t / 0.004) * std::exp(-3.6 * t / double(durationSec)));
        float sum = 0.f;
        for (std::size_t k = 0; k < freqsHz.size(); ++k) {
            double f = double(freqsHz[k]);
            sum += float(std::sin(2. * pi * f * t) + 0.28 * std::sin(2. * pi * f * 2.0 * t) *
                                                         std::exp(-6. * t / double(durationSec)));
        }
        clip->samples[i] = std::clamp(sum * norm * env, -1.f, 1.f);
    }
    return clip;
}

AudioClipPtr SoundSynth::impact(float baseHz, float durationSec, float noiseMix, float amplitude,
                                std::uint32_t sampleRate, std::uint64_t seed) {
    durationSec = std::max(0.03f, durationSec);
    sampleRate = std::max(8000u, sampleRate);
    const std::size_t n = std::size_t(std::ceil(double(durationSec) * double(sampleRate)));
    auto clip = std::make_shared<AudioClip>();
    clip->sampleRate = sampleRate;
    clip->channels = 1;
    clip->samples.resize(n);

    Rng rng{seed ^ 0x517cc1b727220a95ull};
    double phase = 0.;
    float lp = 0.f;
    const double invSr = 1. / double(sampleRate);
    for (std::size_t i = 0; i < n; ++i) {
        double t = double(i) * invSr;
        double u = t / double(durationSec);
        double hz = double(baseHz) * (0.28 + 1.65 * std::exp(-11. * u));
        phase += hz * invSr;
        float sub = float(std::sin(phase * 2. * pi)) * float(std::exp(-5.5 * u));
        float noise = rng.nextSigned();
        float alpha = float(std::clamp(0.38 * std::exp(-4.5 * u) + 0.03, 0.01, 0.5));
        lp += alpha * (noise - lp);
        float burst = lp * float(std::exp(-7.5 * u));
        float attack = float(std::min(1., t / 0.002));
        float tailFade = float(std::clamp((1. - u) / 0.08, 0., 1.));
        float v = (sub * (1.f - noiseMix) + burst * noiseMix * 1.8f) * attack * tailFade * amplitude;
        clip->samples[i] = std::clamp(std::tanh(v * 1.15f), -1.f, 1.f);
    }
    return clip;
}

AudioClipPtr SoundSynth::ambienceBed(float durationSec, float cutoffHz, float droneHz,
                                     float amplitude, std::uint32_t sampleRate,
                                     std::uint64_t seed) {
    durationSec = std::max(0.5f, durationSec);
    sampleRate = std::max(8000u, sampleRate);
    const std::size_t n = std::size_t(std::ceil(double(durationSec) * double(sampleRate)));
    auto clip = std::make_shared<AudioClip>();
    clip->sampleRate = sampleRate;
    clip->channels = 2;
    clip->samples.resize(n * 2);

    Rng rngL{seed ^ 0x9e3779b97f4a7c15ull}, rngR{seed ^ 0xbf58476d1ce4e5b9ull};
    PinkState pinkL, pinkR;
    const double invSr = 1. / double(sampleRate);
    const float rc = 1.f / (2.f * float(pi) * std::max(40.f, cutoffHz));
    const float alpha = float(invSr) / (rc + float(invSr));
    // Snap drone frequency to an exact integer cycle over durationSec so the loop is seamless!
    const double cycles = std::max(1., std::round(double(droneHz) * double(durationSec)));
    const double exactDrone = cycles / double(durationSec);

    std::vector<float> rawL(n), rawR(n);
    float lpL = 0.f, lpR = 0.f;
    // Warm up filter slightly so start and end match cleanly
    for (int w = 0; w < 256; ++w) {
        lpL += alpha * (pinkL.next(rngL) - lpL);
        lpR += alpha * (pinkR.next(rngR) - lpR);
    }
    for (std::size_t i = 0; i < n; ++i) {
        double t = double(i) * invSr;
        double lfo = 0.65 + 0.35 * std::sin(2. * pi * t / double(durationSec));
        lpL += alpha * (pinkL.next(rngL) - lpL);
        lpR += alpha * (pinkR.next(rngR) - lpR);
        float droneL = float(std::sin(2. * pi * exactDrone * t) * 0.25 +
                             std::sin(2. * pi * exactDrone * 1.5 * t) * 0.14);
        float droneR = float(std::sin(2. * pi * exactDrone * t + 0.4) * 0.25 +
                             std::sin(2. * pi * exactDrone * 1.5 * t + 0.9) * 0.14);
        rawL[i] = float(lpL * 1.8 * lfo) + droneL;
        rawR[i] = float(lpR * 1.8 * lfo) + droneR;
    }
    // Cross-fade last 10% into first 10% for an imperceptible zero-click seamless loop
    const std::size_t fade = std::min(n / 10, std::size_t(sampleRate / 2));
    for (std::size_t i = 0; i < n; ++i) {
        float l = rawL[i], r = rawR[i];
        if (i < fade) {
            float u = float(i) / float(fade);
            l = rawL[i] * u + rawL[n - fade + i] * (1.f - u);
            r = rawR[i] * u + rawR[n - fade + i] * (1.f - u);
        }
        clip->samples[i * 2 + 0] = std::clamp(l * amplitude, -1.f, 1.f);
        clip->samples[i * 2 + 1] = std::clamp(r * amplitude, -1.f, 1.f);
    }
    return clip;
}
} // namespace sos
