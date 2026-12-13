#pragma once
#include "core/Math.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>
namespace sos {
enum class AudioBus : std::uint8_t { Master = 0, Sfx = 1, Music = 2, Ambience = 3, Ui = 4 };
inline constexpr std::size_t audioBusCount = 5;

enum class AttenuationModel : std::uint8_t { InverseClamped = 0, Linear = 1, Exponential = 2 };

enum class ReverbPreset : std::uint8_t { None = 0, Room = 1, Hall = 2, Cave = 3, Outdoor = 4 };

inline const char *reverbPresetName(ReverbPreset p) {
    constexpr const char *names[] = {"NONE", "ROOM", "HALL", "CAVE", "OUTDOOR"};
    return names[std::min<std::size_t>(std::size_t(p), 4)];
}

/// Flush tiny denormals and non-finite values (NaN/Inf) to zero to prevent subnormal stalls
/// and permanent IIR/reverb NaN lockups.
inline float flushDenormal(float x) {
    return (std::isfinite(x) && std::abs(x) >= 1e-20f) ? x : 0.f;
}

/// Transposed Direct Form II stereo biquad filter (zero allocations).
struct StereoBiquad {
    float b0 = 1.f, b1 = 0.f, b2 = 0.f, a1 = 0.f, a2 = 0.f;
    float z1L = 0.f, z2L = 0.f, z1R = 0.f, z2R = 0.f;
    bool active = false;

    void reset() { z1L = z2L = z1R = z2R = 0.f; }
    void bypass() {
        active = false;
        b0 = 1.f;
        b1 = b2 = a1 = a2 = 0.f;
    }
    void setLowPass(float cutoffHz, float q, float sampleRate) {
        if (!std::isfinite(cutoffHz) || !std::isfinite(q) || !std::isfinite(sampleRate) ||
            sampleRate <= 0.f || cutoffHz <= 0.f || cutoffHz >= sampleRate * 0.45f) {
            bypass();
            return;
        }
        float fc = std::clamp(cutoffHz, 40.f, sampleRate * 0.45f);
        float w0 = 2.f * float(pi) * fc / sampleRate;
        float cosW = std::cos(w0), sinW = std::sin(w0);
        float alpha = sinW / (2.f * std::max(0.2f, q));
        float invA0 = 1.f / (1.f + alpha);
        b0 = ((1.f - cosW) * 0.5f) * invA0;
        b1 = (1.f - cosW) * invA0;
        b2 = b0;
        a1 = (-2.f * cosW) * invA0;
        a2 = (1.f - alpha) * invA0;
        active = true;
    }
    void process(float &l, float &r) {
        if (!active)
            return;
        float outL = b0 * l + z1L;
        z1L = flushDenormal(b1 * l - a1 * outL + z2L);
        z2L = flushDenormal(b2 * l - a2 * outL);
        l = outL;

        float outR = b0 * r + z1R;
        z1R = flushDenormal(b1 * r - a1 * outR + z2R);
        z2R = flushDenormal(b2 * r - a2 * outR);
        r = outR;
    }
};

/// Fast stereo 1-pole low-pass filter for distance & rear-hemisphere air absorption.
struct StereoOnePole {
    float yL = 0.f, yR = 0.f;
    float alpha = 1.f;

    void reset() { yL = yR = 0.f; }
    void setCutoff(float cutoffHz, float sampleRate) {
        if (!std::isfinite(cutoffHz) || !std::isfinite(sampleRate) || sampleRate <= 0.f ||
            cutoffHz >= sampleRate * 0.42f || cutoffHz <= 0.f) {
            alpha = 1.f;
            return;
        }
        float fc = std::clamp(cutoffHz, 80.f, sampleRate * 0.42f);
        float rc = 1.f / (2.f * float(pi) * fc);
        float dt = 1.f / sampleRate;
        alpha = std::clamp(dt / (rc + dt), 0.005f, 1.f);
    }
    void process(float &l, float &r) {
        if (alpha >= 0.999f) {
            yL = l;
            yR = r;
            return;
        }
        yL = flushDenormal(yL + alpha * (l - yL));
        yR = flushDenormal(yR + alpha * (r - yR));
        l = yL;
        r = yR;
    }
};

/// Built-in Schroeder/Freeverb algorithmic stereo reverb (8 damped comb filters + 4 series
/// all-pass diffusers per channel, constructor-allocated delay lines, zero runtime allocations).
class StereoReverb {
    static constexpr std::size_t numCombs = 8;
    static constexpr std::size_t numAllpass = 4;

    struct Comb {
        std::vector<float> buf;
        std::size_t pos = 0;
        float filterStore = 0.f;
        void resize(std::size_t n) {
            buf.assign(std::max<std::size_t>(1, n), 0.f);
            filterStore = 0.f;
            pos = 0;
        }
        void clear() {
            std::fill(buf.begin(), buf.end(), 0.f);
            filterStore = 0.f;
            pos = 0;
        }
        float process(float in, float feedback, float damp1, float damp2) {
            float out = buf[pos];
            filterStore = flushDenormal(out * damp2 + filterStore * damp1);
            buf[pos] = flushDenormal(in + filterStore * feedback);
            if (++pos >= buf.size())
                pos = 0;
            return out;
        }
    };
    struct AllPass {
        std::vector<float> buf;
        std::size_t pos = 0;
        void resize(std::size_t n) {
            buf.assign(std::max<std::size_t>(1, n), 0.f);
            pos = 0;
        }
        void clear() {
            std::fill(buf.begin(), buf.end(), 0.f);
            pos = 0;
        }
        float process(float in) {
            float delayed = buf[pos];
            float out = -in + delayed;
            buf[pos] = flushDenormal(in + delayed * 0.5f);
            if (++pos >= buf.size())
                pos = 0;
            return out;
        }
    };

    std::array<Comb, numCombs> combL, combR;
    std::array<AllPass, numAllpass> apL, apR;
    ReverbPreset preset = ReverbPreset::None;
    float feedback = 0.f, damp1 = 0.3f, damp2 = 0.7f, wetGain = 0.f, width = 1.f;

  public:
    explicit StereoReverb(float sampleRate = 48000.f) {
        // Classic mutually prime Freeverb tunings scaled cleanly from 44.1 kHz to sampleRate
        // (supports 8 kHz through 384 kHz without clamping stereo spread).
        constexpr std::size_t baseCombs[numCombs] = {1116, 1188, 1277, 1356,
                                                     1422, 1491, 1557, 1617};
        constexpr std::size_t baseAp[numAllpass] = {556, 441, 341, 225};
        const double sr = std::isfinite(sampleRate) ? std::clamp(double(sampleRate), 8000.0, 384000.0)
                                                    : 48000.0;
        const double scale = sr / 44100.0;
        const std::size_t spread = std::max<std::size_t>(1, std::size_t(std::lround(23.0 * scale)));
        for (std::size_t i = 0; i < numCombs; ++i) {
            std::size_t lenL = std::max<std::size_t>(16, std::size_t(std::lround(baseCombs[i] * scale)));
            combL[i].resize(lenL);
            combR[i].resize(lenL + spread);
        }
        for (std::size_t i = 0; i < numAllpass; ++i) {
            std::size_t lenL = std::max<std::size_t>(8, std::size_t(std::lround(baseAp[i] * scale)));
            apL[i].resize(lenL);
            apR[i].resize(lenL + spread);
        }
        setPreset(ReverbPreset::None);
    }

    void clear() {
        for (auto &c : combL)
            c.clear();
        for (auto &c : combR)
            c.clear();
        for (auto &a : apL)
            a.clear();
        for (auto &a : apR)
            a.clear();
    }

    void setPreset(ReverbPreset p) {
        if (p == ReverbPreset::None && preset != ReverbPreset::None)
            clear();
        preset = p;
        switch (p) {
        case ReverbPreset::None:
            feedback = 0.f;
            damp1 = 0.5f;
            wetGain = 0.f;
            width = 1.f;
            break;
        case ReverbPreset::Room:
            feedback = 0.68f;
            damp1 = 0.45f;
            wetGain = 0.28f;
            width = 0.85f;
            break;
        case ReverbPreset::Hall:
            feedback = 0.82f;
            damp1 = 0.28f;
            wetGain = 0.36f;
            width = 1.0f;
            break;
        case ReverbPreset::Cave:
            feedback = 0.91f;
            damp1 = 0.16f;
            wetGain = 0.46f;
            width = 1.0f;
            break;
        case ReverbPreset::Outdoor:
            feedback = 0.56f;
            damp1 = 0.62f;
            wetGain = 0.18f;
            width = 1.0f;
            break;
        }
        damp2 = 1.f - damp1;
    }

    ReverbPreset currentPreset() const { return preset; }
    bool active() const { return preset != ReverbPreset::None && wetGain > 0.f; }

    void process(float inL, float inR, float &outL, float &outR) {
        if (!active()) {
            outL = outR = 0.f;
            return;
        }
        const float input = (inL + inR) * 0.015f;
        float accL = 0.f, accR = 0.f;
        for (std::size_t i = 0; i < numCombs; ++i) {
            accL += combL[i].process(input, feedback, damp1, damp2);
            accR += combR[i].process(input, feedback, damp1, damp2);
        }
        for (std::size_t i = 0; i < numAllpass; ++i) {
            accL = apL[i].process(accL);
            accR = apR[i].process(accR);
        }
        const float w1 = wetGain * (width * 0.5f + 0.5f);
        const float w2 = wetGain * ((1.f - width) * 0.5f);
        outL = accL * w1 + accR * w2;
        outR = accR * w1 + accL * w2;
    }
};

/// Smooth soft-knee master limiter preventing digital clipping under dense mixes.
class SoftLimiter {
    float env = 0.f;
    float attackCoeff = 0.9f, releaseCoeff = 0.002f;

  public:
    explicit SoftLimiter(float sampleRate = 48000.f) {
        float sr = (std::isfinite(sampleRate) && sampleRate > 0.f) ? sampleRate : 48000.f;
        attackCoeff = 1.f - std::exp(-1.f / (0.0015f * sr));  // 1.5 ms attack
        releaseCoeff = 1.f - std::exp(-1.f / (0.085f * sr));  // 85 ms release
    }
    void reset() { env = 0.f; }
    void process(float &l, float &r) {
        if (!std::isfinite(l))
            l = 0.f;
        if (!std::isfinite(r))
            r = 0.f;
        float peak = std::max(std::abs(l), std::abs(r));
        float coeff = peak > env ? attackCoeff : releaseCoeff;
        env = flushDenormal(env + coeff * (peak - env));
        constexpr float thresh = 0.84f;
        float gain = env > thresh ? (thresh / env) : 1.f;
        l *= gain;
        r *= gain;
        // Soft saturation brickwall ceiling inside (-1, 1)
        if (std::abs(l) > thresh)
            l = std::copysign(thresh + (1.f - thresh) * std::tanh((std::abs(l) - thresh) /
                                                                  (1.f - thresh)),
                              l);
        if (std::abs(r) > thresh)
            r = std::copysign(thresh + (1.f - thresh) * std::tanh((std::abs(r) - thresh) /
                                                                  (1.f - thresh)),
                              r);
        l = std::clamp(l, -0.999f, 0.999f);
        r = std::clamp(r, -0.999f, 0.999f);
    }
};
} // namespace sos
