#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <audioclient.h>
#include <ks.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include "audio/AudioDevice.hpp"
#include <atomic>
#include <thread>
namespace sos {
namespace {
// Local KSDATAFORMAT_SUBTYPE_IEEE_FLOAT avoids requiring ksguid.lib linkage across MSVC/MinGW.
constexpr GUID kSubTypeIeeeFloat = {
    0x00000003u, 0x0000u, 0x0010u, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
} // namespace

struct AudioDevice::Impl {
    std::atomic<bool> running{false};
    std::atomic<int> ready{0}; // 0 = pending, 1 = ok, -1 = failed
    std::thread worker;
    AudioMixer *mixer = nullptr;

    ~Impl() {
        running.store(false, std::memory_order_release);
        if (worker.joinable())
            worker.join();
    }
};

AudioDevice::AudioDevice(bool openOutput, std::uint32_t sampleRate) : mixer_(sampleRate) {
    if (!openOutput)
        return;
    auto impl = std::make_unique<Impl>();
    impl->mixer = &mixer_;
    impl->running.store(true, std::memory_order_release);

    impl->worker = std::thread([inst = impl.get()]() {
        auto notifyReady = [&](int value) {
            inst->ready.store(value, std::memory_order_release);
            inst->ready.notify_all();
        };

        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool comInit = SUCCEEDED(hr);
        if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) {
            notifyReady(-1);
            return;
        }
        IMMDeviceEnumerator *enumerator = nullptr;
        IMMDevice *device = nullptr;
        IAudioClient *client = nullptr;
        IAudioRenderClient *render = nullptr;
        WAVEFORMATEX *mixFmt = nullptr;
        HANDLE event = nullptr;
        bool started = false;

        auto cleanup = [&]() {
            if (started && client)
                client->Stop();
            if (event)
                CloseHandle(event);
            if (mixFmt)
                CoTaskMemFree(mixFmt);
            if (render)
                render->Release();
            if (client)
                client->Release();
            if (device)
                device->Release();
            if (enumerator)
                enumerator->Release();
            if (comInit)
                CoUninitialize();
        };

        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                    __uuidof(IMMDeviceEnumerator),
                                    reinterpret_cast<void **>(&enumerator))) ||
            FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device)) ||
            FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                    reinterpret_cast<void **>(&client))) ||
            FAILED(client->GetMixFormat(&mixFmt))) {
            notifyReady(-1);
            cleanup();
            return;
        }

        WAVEFORMATEXTENSIBLE fmt{};
        fmt.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
        fmt.Format.nChannels = 2;
        fmt.Format.nSamplesPerSec = inst->mixer->sampleRate();
        fmt.Format.wBitsPerSample = 32;
        fmt.Format.nBlockAlign = 8;
        fmt.Format.nAvgBytesPerSec = fmt.Format.nSamplesPerSec * 8;
        fmt.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
        fmt.Samples.wValidBitsPerSample = 32;
        fmt.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
        fmt.SubFormat = kSubTypeIeeeFloat;

        constexpr REFERENCE_TIME bufferDuration = 200000; // 20 ms
        DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                      AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        UINT32 bufferFrames = 0;
        if (!event ||
            FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, bufferDuration, 0,
                                      &fmt.Format, nullptr)) ||
            FAILED(client->SetEventHandle(event)) ||
            FAILED(client->GetBufferSize(&bufferFrames)) || bufferFrames == 0 ||
            FAILED(client->GetService(__uuidof(IAudioRenderClient),
                                      reinterpret_cast<void **>(&render)))) {
            notifyReady(-1);
            cleanup();
            return;
        }

        if (FAILED(client->Start())) {
            notifyReady(-1);
            cleanup();
            return;
        }
        started = true;
        notifyReady(1);

        while (inst->running.load(std::memory_order_acquire)) {
            WaitForSingleObject(event, 40);
            if (!inst->running.load(std::memory_order_acquire))
                break;
            UINT32 padding = 0;
            if (FAILED(client->GetCurrentPadding(&padding)))
                break;
            UINT32 avail = bufferFrames > padding ? bufferFrames - padding : 0;
            if (avail == 0)
                continue;
            BYTE *data = nullptr;
            if (SUCCEEDED(render->GetBuffer(avail, &data)) && data) {
                inst->mixer->renderFrames(reinterpret_cast<float *>(data), std::size_t(avail));
                render->ReleaseBuffer(avail, 0);
            }
        }
        cleanup();
    });

    impl->ready.wait(0, std::memory_order_acquire);
    if (impl->ready.load(std::memory_order_acquire) == 1) {
        impl_ = std::move(impl);
        outputOpen_ = true;
    }
}

AudioDevice::~AudioDevice() { impl_.reset(); }
} // namespace sos
