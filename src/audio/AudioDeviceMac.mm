#include "audio/AudioDevice.hpp"
#include <AudioToolbox/AudioToolbox.h>
#include <cstring>
namespace sos {
struct AudioDevice::Impl {
    AudioComponentInstance unit = nullptr;
    AudioMixer *mixer = nullptr;

    static OSStatus renderCallback(void *inRefCon, AudioUnitRenderActionFlags *,
                                   const AudioTimeStamp *, UInt32, UInt32 inNumberFrames,
                                   AudioBufferList *ioData) {
        auto *self = static_cast<Impl *>(inRefCon);
        if (!self || !self->mixer || !ioData || ioData->mNumberBuffers == 0)
            return noErr;
        if (ioData->mNumberBuffers == 1 && ioData->mBuffers[0].mNumberChannels == 2 &&
            ioData->mBuffers[0].mData != nullptr) {
            auto *out = static_cast<float *>(ioData->mBuffers[0].mData);
            self->mixer->renderFrames(out, std::size_t(inNumberFrames));
        } else {
            for (UInt32 b = 0; b < ioData->mNumberBuffers; ++b)
                if (ioData->mBuffers[b].mData)
                    std::memset(ioData->mBuffers[b].mData, 0, ioData->mBuffers[b].mDataByteSize);
        }
        return noErr;
    }

    ~Impl() {
        if (unit) {
            AudioOutputUnitStop(unit);
            AudioUnitUninitialize(unit);
            AudioComponentInstanceDispose(unit);
            unit = nullptr;
        }
    }
};

AudioDevice::AudioDevice(bool openOutput, std::uint32_t sampleRate) : mixer_(sampleRate) {
    if (!openOutput)
        return;
    auto impl = std::make_unique<Impl>();
    impl->mixer = &mixer_;

    AudioComponentDescription desc{};
    desc.componentType = kAudioUnitType_Output;
    desc.componentSubType = kAudioUnitSubType_DefaultOutput;
    desc.componentManufacturer = kAudioUnitManufacturer_Apple;
    AudioComponent comp = AudioComponentFindNext(nullptr, &desc);
    if (!comp)
        return;
    if (AudioComponentInstanceNew(comp, &impl->unit) != noErr || !impl->unit)
        return;

    AudioStreamBasicDescription fmt{};
    fmt.mSampleRate = double(mixer_.sampleRate());
    fmt.mFormatID = kAudioFormatLinearPCM;
    fmt.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
    fmt.mFramesPerPacket = 1;
    fmt.mChannelsPerFrame = 2;
    fmt.mBitsPerChannel = 32;
    fmt.mBytesPerFrame = 8;
    fmt.mBytesPerPacket = 8;
    if (AudioUnitSetProperty(impl->unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0,
                             &fmt, sizeof(fmt)) != noErr)
        return;

    AURenderCallbackStruct cb{};
    cb.inputProc = &Impl::renderCallback;
    cb.inputProcRefCon = impl.get();
    if (AudioUnitSetProperty(impl->unit, kAudioUnitProperty_SetRenderCallback,
                             kAudioUnitScope_Input, 0, &cb, sizeof(cb)) != noErr)
        return;

    if (AudioUnitInitialize(impl->unit) != noErr)
        return;
    if (AudioOutputUnitStart(impl->unit) != noErr)
        return;

    impl_ = std::move(impl);
    outputOpen_ = true;
}

AudioDevice::~AudioDevice() { impl_.reset(); }
} // namespace sos
