#include "audio/AudioDevice.hpp"
#include <atomic>
#include <dlfcn.h>
#include <thread>
#include <vector>
namespace sos {
struct AudioDevice::Impl {
    std::atomic<bool> running{false};
    std::thread worker;
    void *alsaLib = nullptr;
    void *pcm = nullptr;
    int (*pcmClose)(void *) = nullptr;

    ~Impl() {
        running.store(false, std::memory_order_release);
        if (worker.joinable())
            worker.join();
        if (pcm && pcmClose)
            pcmClose(pcm);
        if (alsaLib)
            dlclose(alsaLib);
    }
};

AudioDevice::AudioDevice(bool openOutput, std::uint32_t sampleRate) : mixer_(sampleRate) {
    if (!openOutput)
        return;
    // Dynamically probe ALSA so Linux builds require zero extra dev packages and run headless.
    void *lib = dlopen("libasound.so.2", RTLD_LAZY);
    if (!lib)
        return;
    using OpenFn = int (*)(void **, const char *, int, int);
    using SetParamsFn = int (*)(void *, int, int, unsigned, unsigned, int, unsigned);
    using WriteiFn = long (*)(void *, const void *, unsigned long);
    using RecoverFn = int (*)(void *, int, int);
    using CloseFn = int (*)(void *);

    auto pcmOpen = reinterpret_cast<OpenFn>(dlsym(lib, "snd_pcm_open"));
    auto pcmSetParams = reinterpret_cast<SetParamsFn>(dlsym(lib, "snd_pcm_set_params"));
    auto pcmWritei = reinterpret_cast<WriteiFn>(dlsym(lib, "snd_pcm_writei"));
    auto pcmRecover = reinterpret_cast<RecoverFn>(dlsym(lib, "snd_pcm_recover"));
    auto pcmClose = reinterpret_cast<CloseFn>(dlsym(lib, "snd_pcm_close"));
    if (!pcmOpen || !pcmSetParams || !pcmWritei || !pcmRecover || !pcmClose) {
        dlclose(lib);
        return;
    }

    void *pcm = nullptr;
    // SND_PCM_STREAM_PLAYBACK = 0, SND_PCM_FORMAT_FLOAT_LE = 14, SND_PCM_ACCESS_RW_INTERLEAVED = 3
    if (pcmOpen(&pcm, "default", 0, 0) < 0 ||
        pcmSetParams(pcm, 14, 3, 2, mixer_.sampleRate(), 1, 25000) < 0) {
        if (pcm)
            pcmClose(pcm);
        dlclose(lib);
        return;
    }

    auto impl = std::make_unique<Impl>();
    impl->alsaLib = lib;
    impl->pcm = pcm;
    impl->pcmClose = pcmClose;
    impl->running.store(true, std::memory_order_release);
    impl->worker = std::thread([this, inst = impl.get(), pcmWritei, pcmRecover]() {
        constexpr std::size_t chunk = 512;
        std::vector<float> buf(chunk * 2);
        while (inst->running.load(std::memory_order_acquire)) {
            mixer_.renderFrames(buf.data(), chunk);
            long written = pcmWritei(inst->pcm, buf.data(), chunk);
            if (written < 0)
                pcmRecover(inst->pcm, int(written), 1);
        }
    });

    impl_ = std::move(impl);
    outputOpen_ = true;
}

AudioDevice::~AudioDevice() { impl_.reset(); }
} // namespace sos
