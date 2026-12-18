#include "audio/AudioMixer.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#if defined(__x86_64__) || defined(_M_X64)
#include <xmmintrin.h>
#include <pmmintrin.h>
#endif
namespace sos {
namespace {
constexpr double speedOfSound = 343.0;

/// Hardware Flush-To-Zero / Denormals-Are-Zero RAII guard for real-time audio callbacks.
struct ScopedFtz {
#if defined(__aarch64__) && !defined(_MSC_VER)
    std::uint64_t saved = 0;
    ScopedFtz() {
        asm volatile("mrs %0, fpcr" : "=r"(saved));
        std::uint64_t next = saved | (1ull << 24); // FPCR.FZ
        asm volatile("msr fpcr, %0" : : "r"(next));
    }
    ~ScopedFtz() { asm volatile("msr fpcr, %0" : : "r"(saved)); }
#elif defined(__x86_64__) || defined(_M_X64)
    unsigned savedFtz = 0;
    unsigned savedDaz = 0;
    ScopedFtz() {
        savedFtz = _MM_GET_FLUSH_ZERO_MODE();
        savedDaz = _MM_GET_DENORMALS_ZERO_MODE();
        _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
        _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
    }
    ~ScopedFtz() {
        _MM_SET_FLUSH_ZERO_MODE(savedFtz);
        _MM_SET_DENORMALS_ZERO_MODE(savedDaz);
    }
#else
    ScopedFtz() = default;
    ~ScopedFtz() = default;
#endif
};

float finiteOr(float v, float def) { return std::isfinite(v) ? v : def; }
double finiteOr(double v, double def) { return std::isfinite(v) ? v : def; }
Vec3 finiteVec3(Vec3 v, Vec3 def = {}) {
    return {finiteOr(v.x, def.x), finiteOr(v.y, def.y), finiteOr(v.z, def.z)};
}

VoiceParams sanitizeParams(VoiceParams p) {
    if (std::size_t(p.bus) >= audioBusCount)
        p.bus = AudioBus::Sfx;
    p.volume = std::clamp(finiteOr(p.volume, 1.f), 0.f, 4.f);
    p.pitch = std::clamp(finiteOr(p.pitch, 1.f), 0.125f, 4.f);
    p.position = finiteVec3(p.position);
    p.velocity = finiteVec3(p.velocity);
    p.minDistance = std::clamp(finiteOr(p.minDistance, 2.f), 0.1f, 1e5f);
    p.maxDistance = std::clamp(finiteOr(p.maxDistance, 36.f), p.minDistance + 0.1f, 1e6f);
    p.rolloff = std::clamp(finiteOr(p.rolloff, 1.f), 0.01f, 100.f);
    p.dopplerFactor = std::clamp(finiteOr(p.dopplerFactor, 0.f), 0.f, 4.f);
    p.reverbSend = std::clamp(finiteOr(p.reverbSend, 0.25f), 0.f, 1.f);
    p.lowPassCutoff = std::max(0.f, finiteOr(p.lowPassCutoff, 0.f));
    p.fadeInSec = std::clamp(finiteOr(p.fadeInSec, 0.005f), 0.001f, 30.f);
    return p;
}

AudioListenerState sanitizeListener(AudioListenerState s) {
    s.position = finiteVec3(s.position);
    s.forward = unit(finiteVec3(s.forward, {0, 0, -1}), {0, 0, -1});
    s.right = unit(finiteVec3(s.right, {1, 0, 0}), {1, 0, 0});
    s.up = unit(finiteVec3(s.up, {0, 1, 0}), {0, 1, 0});
    s.velocity = finiteVec3(s.velocity);
    return s;
}

inline float hermite(float y0, float y1, float y2, float y3, float t) {
    float c0 = y1;
    float c1 = 0.5f * (y2 - y0);
    float c2 = y0 - 2.5f * y1 + 2.f * y2 - 0.5f * y3;
    float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + c0;
}

inline void sampleClipHermite(const AudioClip &clip, double phase, bool loop, float &outL,
                              float &outR) {
    const std::size_t n = clip.frameCount();
    if (n == 0 || !std::isfinite(phase) || phase < 0.0) {
        outL = outR = 0.f;
        return;
    }
    const double clampedPhase =
        loop ? std::fmod(phase, double(n)) : std::min(phase, double(n - 1));
    const std::int64_t i1 = static_cast<std::int64_t>(std::floor(clampedPhase));
    const float frac = float(clampedPhase - double(i1));

    auto idx = [&](std::int64_t k) -> std::size_t {
        if (loop) {
            std::int64_t m = k % std::int64_t(n);
            if (m < 0)
                m += std::int64_t(n);
            return std::size_t(m);
        }
        return std::size_t(std::clamp<std::int64_t>(k, 0, std::int64_t(n) - 1));
    };

    const std::size_t k0 = idx(i1 - 1);
    const std::size_t k1 = idx(i1);
    const std::size_t k2 = idx(i1 + 1);
    const std::size_t k3 = idx(i1 + 2);

    if (clip.channels == 1) {
        float s = hermite(clip.samples[k0], clip.samples[k1], clip.samples[k2], clip.samples[k3],
                          frac);
        outL = outR = flushDenormal(s);
    } else {
        outL = flushDenormal(hermite(clip.samples[k0 * 2], clip.samples[k1 * 2],
                                     clip.samples[k2 * 2], clip.samples[k3 * 2], frac));
        outR = flushDenormal(hermite(clip.samples[k0 * 2 + 1], clip.samples[k1 * 2 + 1],
                                     clip.samples[k2 * 2 + 1], clip.samples[k3 * 2 + 1], frac));
    }
}
} // namespace

AudioMixer::AudioMixer(std::uint32_t sampleRate)
    : sampleRate_(std::clamp(sampleRate, 8000u, 384000u)),
      state_(std::make_unique<State>(sampleRate_)) {}

AudioMixer::~AudioMixer() {
    if (!state_)
        return;
    for (auto &v : state_->voices)
        v.clip.reset();
    for (std::size_t i = 0; i < state_->deferredRetireCount; ++i)
        state_->deferredRetire[i].reset();
    state_->deferredRetireCount = 0;
    collectRetired();
}

void AudioMixer::flushDeferredRetire() {
    std::size_t keep = 0;
    for (std::size_t i = 0; i < state_->deferredRetireCount; ++i) {
        if (!state_->deferredRetire[i])
            continue;
        if (!state_->retiredClips.push(std::move(state_->deferredRetire[i]))) {
            if (keep != i)
                state_->deferredRetire[keep] = std::move(state_->deferredRetire[i]);
            ++keep;
        }
    }
    state_->deferredRetireCount = keep;
}

void AudioMixer::retireClip(AudioClipPtr &clip) {
    flushDeferredRetire();
    if (!clip)
        return;
    // Push to lock-free retirement queue so ~AudioClip() executes on the main thread.
    // Because SpscQueue::push(T&&) only moves on success, clip remains valid if the queue is full.
    if (state_->retiredClips.push(std::move(clip)))
        return;
    if (state_->deferredRetireCount < state_->deferredRetire.size()) {
        state_->deferredRetire[state_->deferredRetireCount++] = std::move(clip);
        return;
    }
    // Last-resort fallback only if 511 + 64 retirements pile up without collectRetired().
    clip.reset();
}

void AudioMixer::collectRetired() {
    AudioClipPtr dead;
    while (state_->retiredClips.pop(dead))
        dead.reset();
}

std::uint64_t AudioMixer::play(AudioClipPtr clip, const VoiceParams &params) {
    if (!clip || !clip->valid())
        return 0;
    std::uint64_t handle = state_->nextHandle++;
    Command cmd;
    cmd.kind = CmdKind::Play;
    cmd.handle = handle;
    cmd.clip = std::move(clip);
    cmd.params = sanitizeParams(params);
    if (!state_->commands.push(std::move(cmd)))
        return 0;
    return handle;
}

void AudioMixer::updateVoice(std::uint64_t handle, const VoiceParams &params) {
    if (!handle)
        return;
    Command cmd;
    cmd.kind = CmdKind::UpdateVoice;
    cmd.handle = handle;
    cmd.params = sanitizeParams(params);
    state_->commands.push(std::move(cmd));
}

void AudioMixer::stopVoice(std::uint64_t handle, float fadeOutSec) {
    if (!handle)
        return;
    Command cmd;
    cmd.kind = CmdKind::StopVoice;
    cmd.handle = handle;
    cmd.scalar = std::clamp(finiteOr(fadeOutSec, 0.01f), 0.002f, 30.f);
    state_->commands.push(std::move(cmd));
}

void AudioMixer::setVoicePaused(std::uint64_t handle, bool paused) {
    if (!handle)
        return;
    Command cmd;
    cmd.kind = CmdKind::SetPaused;
    cmd.handle = handle;
    cmd.flag = paused;
    state_->commands.push(std::move(cmd));
}

void AudioMixer::stopAll(float fadeOutSec, bool includeUi) {
    Command cmd;
    cmd.kind = CmdKind::StopAll;
    cmd.scalar = std::clamp(finiteOr(fadeOutSec, 0.015f), 0.002f, 30.f);
    cmd.flag = includeUi;
    state_->commands.push(std::move(cmd));
}

void AudioMixer::setListener(const AudioListenerState &state) {
    Command cmd;
    cmd.kind = CmdKind::SetListener;
    cmd.listener = sanitizeListener(state);
    state_->commands.push(std::move(cmd));
}

void AudioMixer::setBusVolume(AudioBus bus, float volume) {
    Command cmd;
    cmd.kind = CmdKind::SetBus;
    cmd.bus = bus;
    cmd.scalar = std::clamp(finiteOr(volume, 1.f), 0.f, 2.f);
    cmd.flag = false; // false = set volume
    state_->commands.push(std::move(cmd));
}

void AudioMixer::setBusMuted(AudioBus bus, bool muted) {
    Command cmd;
    cmd.kind = CmdKind::SetBus;
    cmd.bus = bus;
    cmd.scalar = muted ? 1.f : 0.f;
    cmd.flag = true; // true = set mute
    state_->commands.push(std::move(cmd));
}

void AudioMixer::setReverb(ReverbPreset preset) {
    Command cmd;
    cmd.kind = CmdKind::SetReverb;
    cmd.reverb = preset;
    state_->commands.push(std::move(cmd));
}

AudioMixer::Voice *AudioMixer::findVoice(std::uint64_t handle) {
    for (auto &v : state_->voices)
        if (v.active && v.handle == handle)
            return &v;
    return nullptr;
}

AudioMixer::Voice *AudioMixer::allocateVoice(bool isMusic) {
    for (auto &v : state_->voices)
        if (!v.active)
            return &v;
    // All 64 voices busy: steal the quietest (or oldest) non-music voice, preferring stopping ones.
    Voice *victim = nullptr;
    float bestScore = 1e9f;
    for (auto &v : state_->voices) {
        if (v.params.isMusic && !isMusic)
            continue;
        float loudness = (v.smoothGainL + v.smoothGainR) * 0.5f * v.envGain;
        float score = v.stopping ? (loudness - 10.f) : loudness;
        if (!victim || score < bestScore ||
            (std::abs(score - bestScore) < 1e-4f && v.startOrder < victim->startOrder)) {
            victim = &v;
            bestScore = score;
        }
    }
    if (victim)
        retireClip(victim->clip);
    return victim;
}

void AudioMixer::startVoice(Voice &v, std::uint64_t handle, AudioClipPtr clip,
                            const VoiceParams &params) {
    retireClip(v.clip);
    v.handle = handle;
    v.clip = std::move(clip);
    v.params = sanitizeParams(params);
    v.phase = 0.;
    v.paused = false;
    v.stopping = false;
    v.active = true;
    v.startOrder = state_->voiceOrder++;
    v.airFilter.reset();
    v.voiceFilter.reset();
    v.lastAppliedCutoff = -1.f;
    v.smoothDoppler = 1.f;

    float fadeSamples = std::max(1.f, std::max(0.003f, v.params.fadeInSec) * float(sampleRate_));
    v.envGain = 0.f;
    v.envStep = 1.f / fadeSamples;

    const auto busIdx = std::size_t(v.params.bus);
    const float busGain =
        (busIdx < audioBusCount && !state_->buses[busIdx].muted) ? state_->buses[busIdx].volume : 0.f;

    float gL = 1.f, gR = 1.f, dop = 1.f, airCut = 22000.f;
    computeSpatial(v, gL, gR, dop, airCut);
    v.smoothGainL = gL * busGain;
    v.smoothGainR = gR * busGain;
    v.smoothDoppler = dop;
    v.airFilter.setCutoff(airCut, float(sampleRate_));
    if (v.params.lowPassCutoff > 0.f) {
        v.voiceFilter.setLowPass(v.params.lowPassCutoff, 0.707f, float(sampleRate_));
        v.lastAppliedCutoff = v.params.lowPassCutoff;
    } else {
        v.voiceFilter.bypass();
    }
}

void AudioMixer::drainCommands() {
    flushDeferredRetire();
    Command cmd;
    while (state_->commands.pop(cmd)) {
        switch (cmd.kind) {
        case CmdKind::Play:
            if (cmd.clip && cmd.clip->valid()) {
                if (Voice *v = allocateVoice(cmd.params.isMusic))
                    startVoice(*v, cmd.handle, std::move(cmd.clip), cmd.params);
                else
                    retireClip(cmd.clip);
            }
            break;
        case CmdKind::UpdateVoice:
            if (Voice *v = findVoice(cmd.handle)) {
                VoiceParams clean = sanitizeParams(cmd.params);
                v->params.bus = clean.bus;
                v->params.volume = clean.volume;
                v->params.pitch = clean.pitch;
                v->params.loop = clean.loop;
                v->params.spatial = clean.spatial;
                v->params.position = clean.position;
                v->params.velocity = clean.velocity;
                v->params.minDistance = clean.minDistance;
                v->params.maxDistance = clean.maxDistance;
                v->params.rolloff = clean.rolloff;
                v->params.attenuation = clean.attenuation;
                v->params.dopplerFactor = clean.dopplerFactor;
                v->params.reverbSend = clean.reverbSend;
                v->params.lowPassCutoff = clean.lowPassCutoff;
            }
            break;
        case CmdKind::StopVoice:
            if (Voice *v = findVoice(cmd.handle)) {
                v->stopping = true;
                float fadeSamples = std::max(1.f, cmd.scalar * float(sampleRate_));
                v->envStep = -std::max(v->envGain, 0.01f) / fadeSamples;
            }
            break;
        case CmdKind::SetPaused:
            if (Voice *v = findVoice(cmd.handle))
                v->paused = cmd.flag;
            break;
        case CmdKind::StopAll: {
            float fadeSamples = std::max(1.f, cmd.scalar * float(sampleRate_));
            for (auto &v : state_->voices) {
                if (!v.active)
                    continue;
                if (!cmd.flag && v.params.bus == AudioBus::Ui)
                    continue;
                v.stopping = true;
                v.envStep = -std::max(v.envGain, 0.01f) / fadeSamples;
            }
            break;
        }
        case CmdKind::SetListener:
            state_->listener = sanitizeListener(cmd.listener);
            break;
        case CmdKind::SetBus: {
            auto idx = std::size_t(cmd.bus);
            if (idx < audioBusCount) {
                if (cmd.flag)
                    state_->buses[idx].muted = cmd.scalar > 0.5f;
                else
                    state_->buses[idx].volume = std::clamp(finiteOr(cmd.scalar, 1.f), 0.f, 2.f);
            }
            break;
        }
        case CmdKind::SetReverb:
            state_->reverb.setPreset(cmd.reverb);
            break;
        }
    }
}

void AudioMixer::computeSpatial(const Voice &v, float &gainL, float &gainR, float &doppler,
                                float &airCutoff) const {
    const float vol = std::max(0.f, finiteOr(v.params.volume, 1.f));
    if (!v.params.spatial) {
        gainL = gainR = vol;
        doppler = 1.f;
        airCutoff = 22000.f;
        return;
    }

    const auto &listener = state_->listener;
    Vec3 delta = v.params.position - listener.position;
    double dist = length(delta);
    if (!std::isfinite(dist)) {
        gainL = gainR = 0.f;
        doppler = 1.f;
        airCutoff = 22000.f;
        return;
    }
    const double minD = std::max(0.1, finiteOr(double(v.params.minDistance), 2.0));
    const double maxD = std::max(minD + 0.1, finiteOr(double(v.params.maxDistance), 36.0));
    const double roll = std::max(0.01, finiteOr(double(v.params.rolloff), 1.0));

    double atten = 1.;
    if (dist >= maxD) {
        atten = 0.;
    } else if (dist > minD) {
        switch (v.params.attenuation) {
        case AttenuationModel::InverseClamped: {
            double raw = minD / (minD + roll * (dist - minD));
            double edge = smooth(maxD, maxD * 0.9, dist);
            atten = raw * edge;
            break;
        }
        case AttenuationModel::Linear:
            atten = std::clamp(1. - (dist - minD) / (maxD - minD), 0., 1.);
            break;
        case AttenuationModel::Exponential:
            atten = std::pow(dist / minD, -roll) * smooth(maxD, maxD * 0.9, dist);
            break;
        }
    }
    if (!std::isfinite(atten))
        atten = 0.;

    Vec3 dir = dist > 1e-6 ? delta * float(1.0 / dist) : listener.forward;
    double panScale = std::clamp(dist / minD, 0., 1.);
    double pan = std::clamp(finiteOr(dot(dir, listener.right) * panScale, 0.0), -1., 1.);
    double angle = (pan + 1.) * (pi * 0.25); // 0 = full left, pi/2 = full right
    float panL = float(std::cos(angle) * 1.41421356);
    float panR = float(std::sin(angle) * 1.41421356);

    float total = float(atten) * vol;
    gainL = flushDenormal(total * panL);
    gainR = flushDenormal(total * panR);

    double distFrac = std::clamp((dist - minD) / (maxD - minD), 0., 1.);
    double frontness = finiteOr(double(dot(dir, listener.forward)), 1.0);
    double rearDip = frontness < 0. ? (-frontness) * panScale : 0.;
    double cutoff = 18500. - distFrac * 14500. - rearDip * 7500.;
    airCutoff = float(std::clamp(cutoff, 2400., 22000.));

    if (v.params.dopplerFactor > 1e-4f && dist > 1e-4) {
        double vRel = finiteOr(double(dot(v.params.velocity - listener.velocity, dir)), 0.0);
        double denom = std::max(45.0, speedOfSound + vRel * double(v.params.dopplerFactor));
        doppler = float(std::clamp(speedOfSound / denom, 0.5, 2.0));
    } else {
        doppler = 1.f;
    }
}

void AudioMixer::renderFrames(float *interleavedStereo, std::size_t frameCount) {
    if (!interleavedStereo || frameCount == 0)
        return;
    ScopedFtz ftzGuard;
    auto t0 = std::chrono::steady_clock::now();
    drainCommands();

    const bool masterMuted = state_->buses[std::size_t(AudioBus::Master)].muted;
    const float masterVol =
        masterMuted ? 0.f : state_->buses[std::size_t(AudioBus::Master)].volume;

    // Process in small 64-frame DSP sub-blocks for crisp parameter smoothing with zero heap allocs.
    constexpr std::size_t blockMax = 64;
    float dryL[blockMax], dryR[blockMax];
    float revInL[blockMax], revInR[blockMax];

    std::uint32_t activeCount = 0;
    float blockPeak = 0.f;

    std::size_t done = 0;
    while (done < frameCount) {
        const std::size_t n = std::min(blockMax, frameCount - done);
        std::memset(dryL, 0, n * sizeof(float));
        std::memset(dryR, 0, n * sizeof(float));
        std::memset(revInL, 0, n * sizeof(float));
        std::memset(revInR, 0, n * sizeof(float));

        activeCount = 0;
        for (auto &v : state_->voices) {
            if (!v.active)
                continue;
            if (!v.clip || !v.clip->valid() || !std::isfinite(v.phase) || v.phase < 0.0) {
                v.active = false;
                retireClip(v.clip);
                continue;
            }
            ++activeCount;
            if (v.paused)
                continue;

            const auto busIdx = std::size_t(v.params.bus);
            const float busGain =
                (busIdx < audioBusCount && !state_->buses[busIdx].muted)
                    ? state_->buses[busIdx].volume
                    : 0.f;

            float targetGL = 0.f, targetGR = 0.f, targetDop = 1.f, airCut = 22000.f;
            computeSpatial(v, targetGL, targetGR, targetDop, airCut);
            targetGL *= busGain;
            targetGR *= busGain;

            v.airFilter.setCutoff(airCut, float(sampleRate_));
            if (std::abs(v.params.lowPassCutoff - v.lastAppliedCutoff) > 1.f) {
                v.lastAppliedCutoff = v.params.lowPassCutoff;
                if (v.params.lowPassCutoff > 0.f)
                    v.voiceFilter.setLowPass(v.params.lowPassCutoff, 0.707f, float(sampleRate_));
                else
                    v.voiceFilter.bypass();
            }

            const float invN = 1.f / float(n);
            const float stepGL = (targetGL - v.smoothGainL) * invN;
            const float stepGR = (targetGR - v.smoothGainR) * invN;
            v.smoothDoppler = std::clamp(
                finiteOr(v.smoothDoppler + (targetDop - v.smoothDoppler) * 0.25f, 1.f), 0.5f, 2.f);

            const double pitchClamped =
                std::clamp(finiteOr(double(v.params.pitch), 1.0), 0.125, 4.0);
            const double phaseInc =
                (double(v.clip->sampleRate) / double(sampleRate_)) * pitchClamped *
                double(v.smoothDoppler);
            if (!std::isfinite(phaseInc) || phaseInc <= 0.0) {
                v.active = false;
                retireClip(v.clip);
                continue;
            }
            const double totalFrames = double(v.clip->frameCount());
            const float revSend =
                (v.params.bus == AudioBus::Ui || v.params.bus == AudioBus::Music)
                    ? 0.f
                    : std::clamp(finiteOr(v.params.reverbSend, 0.f), 0.f, 1.f);

            for (std::size_t i = 0; i < n; ++i) {
                v.smoothGainL += stepGL;
                v.smoothGainR += stepGR;

                if (v.envStep > 0.f) {
                    v.envGain += v.envStep;
                    if (v.envGain >= 1.f) {
                        v.envGain = 1.f;
                        v.envStep = 0.f;
                    }
                } else if (v.envStep < 0.f) {
                    v.envGain += v.envStep;
                    if (v.envGain <= 0.f) {
                        v.envGain = 0.f;
                        v.active = false;
                        retireClip(v.clip);
                        break;
                    }
                }

                float sL = 0.f, sR = 0.f;
                sampleClipHermite(*v.clip, v.phase, v.params.loop, sL, sR);
                v.airFilter.process(sL, sR);
                v.voiceFilter.process(sL, sR);

                const float outL = flushDenormal(sL * v.smoothGainL * v.envGain);
                const float outR = flushDenormal(sR * v.smoothGainR * v.envGain);
                dryL[i] += outL;
                dryR[i] += outR;
                if (revSend > 0.001f) {
                    revInL[i] += outL * revSend;
                    revInR[i] += outR * revSend;
                }

                v.phase += phaseInc;
                if (!std::isfinite(v.phase) || v.phase >= totalFrames) {
                    if (v.params.loop && std::isfinite(v.phase)) {
                        v.phase = std::fmod(v.phase, totalFrames);
                    } else {
                        v.active = false;
                        retireClip(v.clip);
                        break;
                    }
                }
            }
        }

        const bool useRev = state_->reverb.active();
        for (std::size_t i = 0; i < n; ++i) {
            float wetL = 0.f, wetR = 0.f;
            if (useRev)
                state_->reverb.process(revInL[i], revInR[i], wetL, wetR);
            float l = (dryL[i] + wetL) * masterVol;
            float r = (dryR[i] + wetR) * masterVol;
            state_->limiter.process(l, r);
            interleavedStereo[(done + i) * 2 + 0] = l;
            interleavedStereo[(done + i) * 2 + 1] = r;
            blockPeak = std::max(blockPeak, std::max(std::abs(l), std::abs(r)));
        }
        done += n;
    }

    auto t1 = std::chrono::steady_clock::now();
    float us = std::chrono::duration<float, std::micro>(t1 - t0).count();
    statVoices_.store(activeCount, std::memory_order_relaxed);
    statPeak_.store(blockPeak, std::memory_order_relaxed);
    statDspUs_.store(us, std::memory_order_relaxed);
}

AudioTelemetry AudioMixer::telemetry() const {
    return {statVoices_.load(std::memory_order_relaxed),
            statPeak_.load(std::memory_order_relaxed),
            statDspUs_.load(std::memory_order_relaxed)};
}
} // namespace sos
