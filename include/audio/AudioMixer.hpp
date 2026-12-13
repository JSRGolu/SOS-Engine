#pragma once
#include "audio/AudioClip.hpp"
#include "audio/AudioDsp.hpp"
#include "core/Math.hpp"
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
namespace sos {
/// Lock-free Single-Producer Single-Consumer ring buffer for hard real-time audio messaging.
/// Padded to 128 bytes to avoid false sharing on Apple Silicon (M1-M4) and x86_64 alike.
template <class T, std::size_t Capacity> class SpscQueue {
    static_assert((Capacity & (Capacity - 1)) == 0, "SpscQueue capacity must be power of two");
    static constexpr std::size_t kCacheLine = 128;
    std::array<T, Capacity> ring{};
    alignas(kCacheLine) std::atomic<std::size_t> head{0};
    alignas(kCacheLine) std::atomic<std::size_t> tail{0};
    alignas(kCacheLine) char tailPad_[1]{};

  public:
    bool push(T &&item) {
        std::size_t h = head.load(std::memory_order_relaxed);
        std::size_t next = (h + 1) & (Capacity - 1);
        if (next == tail.load(std::memory_order_acquire))
            return false;
        ring[h] = std::move(item);
        head.store(next, std::memory_order_release);
        return true;
    }
    bool push(const T &item) {
        std::size_t h = head.load(std::memory_order_relaxed);
        std::size_t next = (h + 1) & (Capacity - 1);
        if (next == tail.load(std::memory_order_acquire))
            return false;
        ring[h] = item;
        head.store(next, std::memory_order_release);
        return true;
    }
    bool pop(T &out) {
        std::size_t t = tail.load(std::memory_order_relaxed);
        if (t == head.load(std::memory_order_acquire))
            return false;
        out = std::move(ring[t]);
        tail.store((t + 1) & (Capacity - 1), std::memory_order_release);
        return true;
    }
    bool empty() const {
        return head.load(std::memory_order_acquire) == tail.load(std::memory_order_acquire);
    }
};

struct AudioListenerState {
    Vec3 position{};
    Vec3 forward{0, 0, -1};
    Vec3 right{1, 0, 0};
    Vec3 up{0, 1, 0};
    Vec3 velocity{};
};

struct VoiceParams {
    AudioBus bus = AudioBus::Sfx;
    float volume = 1.f;
    float pitch = 1.f;
    bool loop = false;
    bool spatial = false;
    Vec3 position{};
    Vec3 velocity{};
    float minDistance = 2.f;
    float maxDistance = 36.f;
    float rolloff = 1.f;
    AttenuationModel attenuation = AttenuationModel::InverseClamped;
    float dopplerFactor = 0.f;
    float reverbSend = 0.25f;
    float lowPassCutoff = 0.f; // 0 = bypassed
    float fadeInSec = 0.005f;
    bool isMusic = false;
};

struct AudioTelemetry {
    std::uint32_t activeVoices = 0;
    float peakLinear = 0.f;
    float dspMicros = 0.f;
};

/// Real-time 64-voice C++20 audio engine mixer running at 48 kHz stereo float32.
/// Processes all resampling (4-point Hermite), 3D spatialization, Doppler, air-absorption,
/// per-voice biquad filters, 5 mixing buses, algorithmic stereo reverb, and master soft limiting.
/// Safe to drive either from a real-time OS audio callback or offline in headless unit tests.
class AudioMixer {
  public:
    static constexpr std::uint32_t defaultSampleRate = 48000;
    static constexpr std::size_t maxVoices = 64;

  private:
    enum class CmdKind : std::uint8_t {
        Play,
        UpdateVoice,
        StopVoice,
        SetPaused,
        StopAll,
        SetListener,
        SetBus,
        SetReverb,
    };
    struct Command {
        CmdKind kind = CmdKind::StopAll;
        std::uint64_t handle = 0;
        AudioClipPtr clip;
        VoiceParams params{};
        AudioListenerState listener{};
        AudioBus bus = AudioBus::Master;
        ReverbPreset reverb = ReverbPreset::None;
        float scalar = 0.f;
        bool flag = false;
    };

    struct Voice {
        std::uint64_t handle = 0;
        AudioClipPtr clip;
        VoiceParams params{};
        double phase = 0.;
        float envGain = 0.f;
        float envStep = 0.f;
        float smoothGainL = 0.f, smoothGainR = 0.f;
        float smoothDoppler = 1.f;
        float lastAppliedCutoff = -1.f;
        StereoOnePole airFilter;
        StereoBiquad voiceFilter;
        bool active = false;
        bool paused = false;
        bool stopping = false;
        std::uint64_t startOrder = 0;
    };

    struct BusState {
        float volume = 1.f;
        bool muted = false;
    };

    struct State {
        SpscQueue<Command, 512> commands;
        SpscQueue<AudioClipPtr, 512> retiredClips;
        std::array<AudioClipPtr, maxVoices> deferredRetire{};
        std::size_t deferredRetireCount = 0;

        std::array<Voice, maxVoices> voices{};
        std::array<BusState, audioBusCount> buses{};
        AudioListenerState listener{};
        StereoReverb reverb;
        SoftLimiter limiter;
        std::uint64_t nextHandle{1};
        std::uint64_t voiceOrder{1};

        explicit State(std::uint32_t sr) : reverb(float(sr)), limiter(float(sr)) {}
    };

    const std::uint32_t sampleRate_;
    std::unique_ptr<State> state_;

    std::atomic<std::uint32_t> statVoices_{0};
    std::atomic<float> statPeak_{0.f};
    std::atomic<float> statDspUs_{0.f};

    void flushDeferredRetire();
    void retireClip(AudioClipPtr &clip);
    void drainCommands();
    Voice *findVoice(std::uint64_t handle);
    Voice *allocateVoice(bool isMusic);
    void startVoice(Voice &v, std::uint64_t handle, AudioClipPtr clip, const VoiceParams &params);
    void computeSpatial(const Voice &v, float &gainL, float &gainR, float &doppler,
                        float &airCutoff) const;

  public:
    explicit AudioMixer(std::uint32_t sampleRate = defaultSampleRate);
    ~AudioMixer();
    AudioMixer(const AudioMixer &) = delete;
    AudioMixer &operator=(const AudioMixer &) = delete;

    std::uint32_t sampleRate() const { return sampleRate_; }

    // --- Main-thread producer API (lock-free, never blocks audio thread) ---
    std::uint64_t play(AudioClipPtr clip, const VoiceParams &params = {});
    void updateVoice(std::uint64_t handle, const VoiceParams &params);
    void stopVoice(std::uint64_t handle, float fadeOutSec = 0.01f);
    void setVoicePaused(std::uint64_t handle, bool paused);
    void stopAll(float fadeOutSec = 0.015f, bool includeUi = false);
    void setListener(const AudioListenerState &state);
    void setBusVolume(AudioBus bus, float volume);
    void setBusMuted(AudioBus bus, bool muted);
    void setReverb(ReverbPreset preset);

    /// Frees finished AudioClip references on the main thread (call once per frame).
    void collectRetired();

    /// Real-time audio thread entry point: renders `frameCount` interleaved stereo float32 frames.
    /// Guaranteed zero heap allocations and zero blocking locks.
    void renderFrames(float *interleavedStereo, std::size_t frameCount);

    /// Lock-free snapshot of active voice count, peak amplitude, and callback DSP microseconds.
    AudioTelemetry telemetry() const;
};
} // namespace sos
