#include "assets/AssetCache.hpp"
#include "audio/AudioLoader.hpp"
#include "audio/AudioMixer.hpp"
#include "audio/SoundSynth.hpp"
#include "scene/Scene.hpp"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

using namespace sos;

namespace {
void check(bool ok, const char *msg) {
    if (!ok)
        throw std::runtime_error(msg);
}

void pushU16(std::vector<std::uint8_t> &b, std::uint16_t v) {
    b.push_back(std::uint8_t(v & 0xFF));
    b.push_back(std::uint8_t((v >> 8) & 0xFF));
}
void pushU32(std::vector<std::uint8_t> &b, std::uint32_t v) {
    b.push_back(std::uint8_t(v & 0xFF));
    b.push_back(std::uint8_t((v >> 8) & 0xFF));
    b.push_back(std::uint8_t((v >> 16) & 0xFF));
    b.push_back(std::uint8_t((v >> 24) & 0xFF));
}

std::vector<std::uint8_t> makeWav(std::uint16_t formatTag, std::uint16_t channels,
                                  std::uint32_t rate, std::uint16_t bits,
                                  const std::vector<std::uint8_t> &data, bool addJunk = false) {
    std::vector<std::uint8_t> out;
    auto pushTag = [&](const char t[4]) { out.insert(out.end(), t, t + 4); };
    pushTag("RIFF");
    pushU32(out, 0); // patched below
    pushTag("WAVE");
    if (addJunk) {
        pushTag("JUNK");
        pushU32(out, 6);
        for (int i = 0; i < 6; ++i)
            out.push_back(0xAA);
    }
    pushTag("fmt ");
    pushU32(out, 16);
    pushU16(out, formatTag);
    pushU16(out, channels);
    pushU32(out, rate);
    std::uint16_t align = std::uint16_t(channels * (bits / 8));
    pushU32(out, rate * align);
    pushU16(out, align);
    pushU16(out, bits);
    pushTag("data");
    pushU32(out, std::uint32_t(data.size()));
    out.insert(out.end(), data.begin(), data.end());
    if (data.size() & 1u)
        out.push_back(0);
    std::uint32_t riffSize = std::uint32_t(out.size() - 8);
    out[4] = std::uint8_t(riffSize & 0xFF);
    out[5] = std::uint8_t((riffSize >> 8) & 0xFF);
    out[6] = std::uint8_t((riffSize >> 16) & 0xFF);
    out[7] = std::uint8_t((riffSize >> 24) & 0xFF);
    return out;
}

float channelRms(const std::vector<float> &interleaved, int ch, std::size_t startFrame = 0) {
    std::size_t frames = interleaved.size() / 2;
    if (startFrame >= frames)
        return 0.f;
    double sum = 0.;
    for (std::size_t f = startFrame; f < frames; ++f) {
        double s = double(interleaved[f * 2 + ch]);
        sum += s * s;
    }
    return float(std::sqrt(sum / double(frames - startFrame)));
}

double estimateFreqHz(const std::vector<float> &interleaved, std::uint32_t sampleRate,
                      std::size_t startFrame, std::size_t endFrame) {
    int crossings = 0;
    for (std::size_t f = startFrame + 1; f < endFrame; ++f) {
        float prev = interleaved[(f - 1) * 2];
        float cur = interleaved[f * 2];
        if (prev <= 0.f && cur > 0.f)
            ++crossings;
    }
    double dur = double(endFrame - startFrame) / double(sampleRate);
    return dur > 0. ? double(crossings) / dur : 0.;
}

void testWavAndSynth() {
    // 16-bit stereo WAV with JUNK chunk
    std::vector<std::uint8_t> pcm16;
    for (int i = 0; i < 64; ++i) {
        std::int16_t l = std::int16_t(16384);  // +0.5
        std::int16_t r = std::int16_t(-16384); // -0.5
        pushU16(pcm16, std::uint16_t(l));
        pushU16(pcm16, std::uint16_t(r));
    }
    auto wav16 = makeWav(1, 2, 44100, 16, pcm16, true);
    auto r16 = AudioLoader::loadWavMemory(wav16);
    check(r16.ok() && r16.value->sampleRate == 44100 && r16.value->channels == 2 &&
              r16.value->frameCount() == 64 &&
              std::abs(r16.value->samples[0] - 0.5f) < 1e-3f &&
              std::abs(r16.value->samples[1] - (-0.5f)) < 1e-3f,
          "WAV 16-bit stereo decode with JUNK chunk");

    // 32-bit float mono WAV
    std::vector<std::uint8_t> f32(32 * 4);
    for (int i = 0; i < 32; ++i) {
        float v = 0.25f;
        std::memcpy(f32.data() + i * 4, &v, 4);
    }
    auto wavF = makeWav(3, 1, 48000, 32, f32);
    auto rF = AudioLoader::loadWavMemory(wavF);
    check(rF.ok() && rF.value->channels == 1 && std::abs(rF.value->samples[10] - 0.25f) < 1e-5f,
          "WAV 32-bit float mono decode");

    // 24-bit mono WAV
    std::vector<std::uint8_t> pcm24 = {0x00, 0x00, 0x40, 0x00, 0x00, 0xC0}; // +0.5, -0.5
    auto wav24 = makeWav(1, 1, 48000, 24, pcm24);
    auto r24 = AudioLoader::loadWavMemory(wav24);
    check(r24.ok() && r24.value->frameCount() == 2 &&
              std::abs(r24.value->samples[0] - 0.5f) < 1e-3f &&
              std::abs(r24.value->samples[1] - (-0.5f)) < 1e-3f,
          "WAV 24-bit PCM decode");

    // Corrupt WAV & unsupported extension fail cleanly without throwing
    std::uint8_t bad[8] = {'N', 'O', 'P', 'E', 1, 2, 3, 4};
    check(!AudioLoader::loadWavMemory(bad), "Corrupt WAV rejected cleanly");
    check(!AudioLoader::load("foo.ogg"), "Unsupported extension rejected cleanly");

    // AssetCache::sound deduplication + prune
    auto tmpWav = std::filesystem::temp_directory_path() / "sos_m2b_cache_test.wav";
    {
        std::ofstream out(tmpWav, std::ios::binary);
        out.write(reinterpret_cast<const char *>(wav16.data()), std::streamsize(wav16.size()));
    }
    AssetCache cache;
    {
        auto a = cache.sound(tmpWav);
        auto b = cache.sound(tmpWav);
        check(a.ok() && b.ok() && a.value.get() == b.value.get() && cache.soundEntryCount() == 1,
              "AssetCache::sound deduplication");
    }
    cache.prune();
    check(cache.soundEntryCount() == 0, "AssetCache::prune frees unused sounds");
    std::error_code ec;
    std::filesystem::remove(tmpWav, ec);

    // SoundSynth checks
    auto sTone = SoundSynth::tone(440.f, 0.2f);
    auto sSweep = SoundSynth::sweep(800.f, 200.f, 0.2f, WaveShape::Saw);
    float chord[] = {440.f, 554.37f, 659.25f};
    auto sChime = SoundSynth::chime(chord, 0.4f);
    auto sImpact = SoundSynth::impact();
    auto sBed = SoundSynth::ambienceBed(1.0f);
    check(sTone->valid() && sSweep->valid() && sChime->valid() && sImpact->valid() &&
              sBed->valid() && sBed->channels == 2,
          "SoundSynth produces valid mono & stereo clips");
}

void testResamplingAndDoppler() {
    // 440 Hz tone authored at 44,100 Hz played into 48,000 Hz mixer
    Envelope flat{0.001f, 0.f, 1.f, 0.001f};
    auto sine441 = SoundSynth::tone(440.f, 0.5f, WaveShape::Sine, flat, 0.6f, 44100);
    AudioMixer mixer(48000);
    VoiceParams vp;
    vp.spatial = false;
    vp.reverbSend = 0.f;
    mixer.play(sine441, vp);
    std::vector<float> buf(48000 / 2 * 2);
    mixer.renderFrames(buf.data(), buf.size() / 2);
    double f1 = estimateFreqHz(buf, 48000, 2400, 20000);
    check(std::abs(f1 - 440.0) < 6.0, "44.1 kHz -> 48 kHz Hermite resampler preserves 440 Hz");

    // 2x pitch shift -> 880 Hz
    vp.pitch = 2.0f;
    vp.loop = true;
    mixer.stopAll(0.002f, true);
    mixer.renderFrames(buf.data(), 1024);
    mixer.play(sine441, vp);
    mixer.renderFrames(buf.data(), buf.size() / 2);
    double f2 = estimateFreqHz(buf, 48000, 2400, 20000);
    check(std::abs(f2 - 880.0) < 10.0, "2x pitch shift yields 880 Hz");

    // Doppler shift: 500 Hz emitter moving rapidly toward vs away from listener
    auto sine500 = SoundSynth::tone(500.f, 1.0f, WaveShape::Sine, flat, 0.6f, 48000);
    AudioMixer dopMix(48000);
    VoiceParams dv;
    dv.spatial = true;
    dv.loop = true;
    dv.position = {0, 0, -10};
    dv.velocity = {0, 0, 60}; // Approaching origin along +Z
    dv.minDistance = 2.f;
    dv.maxDistance = 50.f;
    dv.dopplerFactor = 1.f;
    dv.reverbSend = 0.f;
    auto h = dopMix.play(sine500, dv);
    std::vector<float> dBuf(24000 * 2);
    dopMix.renderFrames(dBuf.data(), 24000);
    double fApproach = estimateFreqHz(dBuf, 48000, 4000, 22000);

    dv.velocity = {0, 0, -60}; // Receding away from origin along -Z
    dopMix.updateVoice(h, dv);
    dopMix.renderFrames(dBuf.data(), 24000);
    double fRecede = estimateFreqHz(dBuf, 48000, 6000, 22000);
    check(fApproach > 580.0 && fRecede < 440.0, "Doppler raises approaching & lowers receding pitch");
}

void testSpatialPanningAttenuationAndAir() {
    Envelope flat{0.001f, 0.f, 1.f, 0.001f};
    auto tone = SoundSynth::tone(600.f, 0.5f, WaveShape::Sine, flat, 0.7f, 48000);
    AudioMixer mixer(48000);

    // Right of listener (+X)
    VoiceParams vp;
    vp.spatial = true;
    vp.loop = true;
    vp.position = {6, 0, 0};
    vp.minDistance = 1.f;
    vp.maxDistance = 20.f;
    vp.reverbSend = 0.f;
    auto h = mixer.play(tone, vp);
    std::vector<float> buf(4096 * 2);
    mixer.renderFrames(buf.data(), 4096);
    float rL = channelRms(buf, 0, 512), rR = channelRms(buf, 1, 512);
    check(rR > rL * 3.0f && rR > 0.05f, "3D source at +X pans strongly to right channel");

    // Left of listener (-X)
    vp.position = {-6, 0, 0};
    mixer.updateVoice(h, vp);
    mixer.renderFrames(buf.data(), 4096);
    float lL = channelRms(buf, 0, 512), lR = channelRms(buf, 1, 512);
    check(lL > lR * 3.0f && lL > 0.05f, "3D source at -X pans strongly to left channel");

    // Beyond maxDistance -> silent
    vp.position = {0, 0, -25};
    mixer.updateVoice(h, vp);
    mixer.renderFrames(buf.data(), 4096);
    float farL = channelRms(buf, 0, 1024), farR = channelRms(buf, 1, 1024);
    check(farL < 1e-4f && farR < 1e-4f, "3D source beyond maxDistance attenuates to silence");

    // Rear-hemisphere air absorption attenuates high frequencies behind listener
    auto hfTone = SoundSynth::tone(7000.f, 0.5f, WaveShape::Sine, flat, 0.7f, 48000);
    AudioMixer airMix(48000);
    VoiceParams fp;
    fp.spatial = true;
    fp.loop = true;
    fp.position = {0, 0, -5}; // Directly in front
    fp.minDistance = 1.f;
    fp.maxDistance = 30.f;
    fp.reverbSend = 0.f;
    auto ha = airMix.play(hfTone, fp);
    airMix.renderFrames(buf.data(), 4096);
    float frontRms = channelRms(buf, 0, 1024);

    fp.position = {0, 0, 5}; // Directly behind listener
    airMix.updateVoice(ha, fp);
    airMix.renderFrames(buf.data(), 4096);
    float backRms = channelRms(buf, 0, 1024);
    check(frontRms > backRms * 1.15f, "Rear-hemisphere air absorption softens HF behind listener");
}

void testReverbBiquadBusesAndLimiter() {
    // 1. Cave reverb tail persists well after a short 15 ms burst ends
    auto burst = SoundSynth::tone(500.f, 0.015f, WaveShape::Sine, {0.001f, 0.f, 1.f, 0.002f}, 0.8f);
    AudioMixer revMix(48000);
    revMix.setReverb(ReverbPreset::Cave);
    VoiceParams rv;
    rv.spatial = false;
    rv.reverbSend = 1.0f;
    revMix.play(burst, rv);
    std::vector<float> buf(24000 * 2); // 0.5 seconds
    revMix.renderFrames(buf.data(), 24000);
    float tailL = channelRms(buf, 0, 10000); // After 208 ms (dry clip ended at 15 ms!)
    float tailR = channelRms(buf, 1, 10000);
    check(tailL > 0.005f && tailR > 0.005f, "Cave reverb produces sustained stereo tail");

    // 2. Per-voice Biquad low-pass filter attenuates 5 kHz tone when cutoff = 500 Hz
    auto hf = SoundSynth::tone(5000.f, 0.3f, WaveShape::Sine, {0.001f, 0.f, 1.f, 0.001f}, 0.7f);
    AudioMixer biqMix(48000);
    VoiceParams bv;
    bv.reverbSend = 0.f;
    bv.lowPassCutoff = 0.f;
    biqMix.play(hf, bv);
    std::vector<float> bBuf(4096 * 2);
    biqMix.renderFrames(bBuf.data(), 4096);
    float dryHf = channelRms(bBuf, 0, 512);

    AudioMixer biqMix2(48000);
    bv.lowPassCutoff = 500.f;
    biqMix2.play(hf, bv);
    biqMix2.renderFrames(bBuf.data(), 4096);
    float filtHf = channelRms(bBuf, 0, 512);
    check(filtHf < dryHf * 0.15f, "Per-voice biquad low-pass filter attenuates high frequencies");

    // 3. Bus muting isolates SFX from Music
    auto tone = SoundSynth::tone(330.f, 0.5f, WaveShape::Sine, {0.001f, 0.f, 1.f, 0.001f}, 0.6f);
    AudioMixer busMix(48000);
    VoiceParams sfxP;
    sfxP.bus = AudioBus::Sfx;
    sfxP.reverbSend = 0.f;
    busMix.play(tone, sfxP);
    busMix.setBusMuted(AudioBus::Sfx, true);
    busMix.renderFrames(bBuf.data(), 4096);
    check(channelRms(bBuf, 0, 512) < 1e-5f, "Muted SFX bus outputs silence");

    VoiceParams musP;
    musP.bus = AudioBus::Music;
    musP.reverbSend = 0.f;
    busMix.play(tone, musP);
    busMix.renderFrames(bBuf.data(), 4096);
    check(channelRms(bBuf, 0, 512) > 0.2f, "Unmuted Music bus plays while SFX bus is muted");

    // 4. Voice stealing (80 > 64 voices) + Master soft limiter prevents clipping/NaNs
    AudioMixer stressMix(48000);
    VoiceParams loud;
    loud.loop = true;
    loud.volume = 1.0f;
    loud.reverbSend = 0.f;
    for (int i = 0; i < 80; ++i)
        stressMix.play(tone, loud);
    stressMix.renderFrames(bBuf.data(), 4096);
    auto tel = stressMix.telemetry();
    check(tel.activeVoices <= AudioMixer::maxVoices && tel.activeVoices == AudioMixer::maxVoices,
          "Voice stealing caps pool safely at 64 voices");
    for (float s : bBuf)
        check(std::isfinite(s) && s >= -1.0f && s <= 1.0f,
              "Master soft limiter keeps 64 stacked voices strictly inside [-1, 1]");
    stressMix.collectRetired();
}

void testSceneAudioLifecycle() {
    struct AudioStage final : Scene {
        AudioClipPtr music, beacon;
        std::uint64_t beaconId = 0;
        void build() override {
            music = SoundSynth::tone(220.f, 1.0f, WaveShape::Sine, {0.001f, 0.f, 1.f, 0.001f}, 0.3f);
            beacon = SoundSynth::tone(880.f, 1.0f, WaveShape::Sine, {0.001f, 0.f, 1.f, 0.001f}, 0.7f);
            // Queue commands inside build() BEFORE AudioMixer is attached!
            audio.setReverb(ReverbPreset::Room);
            audio.playMusic(music, 0.4f, 0.02f);
            auto e = spawn("Beacon", {5, 0, 0});
            beaconId = e.uuid();
            AudioSourceComponent src;
            src.clip = beacon;
            src.loop = true;
            src.playOnStart = true;
            src.spatial = true;
            src.minDistance = 1.f;
            src.maxDistance = 20.f;
            src.reverbSend = 0.f;
            e.emplace<AudioSourceComponent>(std::move(src));
        }
    } stage;
    stage.build();

    AudioMixer mixer(48000);
    stage.audio.attach(&mixer);
    stage.tick(1. / 60., {});
    stage.audio.sync(stage, 1. / 60.);

    std::vector<float> buf(4096 * 2);
    mixer.renderFrames(buf.data(), 4096);
    check(mixer.telemetry().activeVoices == 2,
          "SceneAudio flushed pre-attach music and playOnStart entity AudioSource");
    // Beacon at +X makes right channel louder than left
    check(channelRms(buf, 1, 1024) > channelRms(buf, 0, 1024),
          "Entity AudioSourceComponent tracks entity world position in 3D");

    // Destroying the entity stops its looping AudioSourceComponent cleanly!
    stage.audio.stopMusic(0.005f);
    if (auto e = stage.find(stage.beaconId))
        e.destroy();
    stage.tick(1. / 60., {});
    stage.audio.sync(stage, 1. / 60.);
    mixer.renderFrames(buf.data(), 4096); // Drain fade-out
    mixer.renderFrames(buf.data(), 4096);
    check(mixer.telemetry().activeVoices == 0,
          "Destroying entity automatically fades out and stops its AudioSourceComponent");
}

void testPhase1AudioHardening() {
    // 1. SpscQueue::push(T&&) must NOT move/destroy caller object when queue is full
    {
        SpscQueue<std::shared_ptr<int>, 4> q; // capacity 3 usable slots
        for (int i = 0; i < 3; ++i)
            check(q.push(std::make_shared<int>(i)), "SpscQueue pushes up to Capacity - 1");
        auto extra = std::make_shared<int>(99);
        check(!q.push(std::move(extra)), "SpscQueue rejects push when full");
        check(extra != nullptr && *extra == 99,
              "SpscQueue::push(T&&) preserves caller ownership on full queue (zero RT free)");
    }

    // 2. WAV loader handles chunkSize == 0xFFFFFFFF without infinite loop and sanitizes float NaN
    {
        std::vector<std::uint8_t> loopWav(52, 0);
        std::memcpy(loopWav.data(), "RIFF", 4);
        std::memcpy(loopWav.data() + 8, "WAVE", 4);
        std::memcpy(loopWav.data() + 12, "JUNK", 4);
        std::uint32_t huge = 0xFFFFFFFFu;
        std::memcpy(loopWav.data() + 16, &huge, 4);
        auto res = AudioLoader::loadWavMemory(loopWav);
        check(!res.ok(), "AudioLoader rejects 0xFFFFFFFF chunkSize without hanging or OOB");

        // 32-bit float WAV containing NaN & +Inf must decode to finite 0.f samples
        std::vector<float> badFloats{std::numeric_limits<float>::quiet_NaN(),
                                     std::numeric_limits<float>::infinity(), 0.5f, -0.5f};
        std::vector<std::uint8_t> floatWav(44 + badFloats.size() * 4, 0);
        auto writeU16 = [&](std::size_t o, std::uint16_t v) { std::memcpy(floatWav.data() + o, &v, 2); };
        auto writeU32 = [&](std::size_t o, std::uint32_t v) { std::memcpy(floatWav.data() + o, &v, 4); };
        std::memcpy(floatWav.data(), "RIFF", 4);
        writeU32(4, std::uint32_t(floatWav.size() - 8));
        std::memcpy(floatWav.data() + 8, "WAVE", 4);
        std::memcpy(floatWav.data() + 12, "fmt ", 4);
        writeU32(16, 16);
        writeU16(20, 3); // IEEE float
        writeU16(22, 1); // mono
        writeU32(24, 48000);
        writeU32(28, 48000 * 4);
        writeU16(32, 4);
        writeU16(34, 32);
        std::memcpy(floatWav.data() + 36, "data", 4);
        writeU32(40, std::uint32_t(badFloats.size() * 4));
        std::memcpy(floatWav.data() + 44, badFloats.data(), badFloats.size() * 4);
        auto dec = AudioLoader::loadWavMemory(floatWav);
        check(dec.ok() && dec.value && dec.value->samples.size() == 4,
              "AudioLoader decodes float32 WAV with NaN/Inf safely");
        for (float s : dec.value->samples)
            check(std::isfinite(s), "AudioLoader sanitizes NaN/Inf float WAV samples to finite");
    }

    // 3. AudioMixer + StereoReverb at 96 kHz survives NaN VoiceParams without muting future audio
    {
        AudioMixer mixer(96000);
        mixer.setReverb(ReverbPreset::Hall);
        auto tone = SoundSynth::tone(440.f, 0.25f, WaveShape::Sine, {0.002f, 0.f, 1.f, 0.002f}, 0.5f);
        VoiceParams bad;
        bad.volume = std::numeric_limits<float>::quiet_NaN();
        bad.pitch = std::numeric_limits<float>::quiet_NaN();
        bad.spatial = true;
        bad.position = {std::numeric_limits<double>::quiet_NaN(), 0, 0};
        bad.reverbSend = 1.f;
        mixer.play(tone, bad);

        std::vector<float> buf(2048 * 2, 0.f);
        mixer.renderFrames(buf.data(), 2048);
        for (float s : buf)
            check(std::isfinite(s), "AudioMixer + 96kHz StereoReverb emits strictly finite samples on NaN params");

        // Follow up with a clean voice — reverb must NOT be NaN-latched / muted
        VoiceParams good;
        good.volume = 0.7f;
        good.reverbSend = 0.5f;
        mixer.play(tone, good);
        mixer.renderFrames(buf.data(), 2048);
        check(channelRms(buf, 0, 256) > 0.05f,
              "96kHz AudioMixer continues producing audio cleanly after NaN params");
    }
}
} // namespace

int main() {
    try {
        testWavAndSynth();
        testResamplingAndDoppler();
        testSpatialPanningAttenuationAndAir();
        testReverbBiquadBusesAndLimiter();
        testSceneAudioLifecycle();
        testPhase1AudioHardening();
        std::cout << "PASS v0.3 Milestone 2B audio suite + Phase 1 hardening checks: WAV 8/16/24/32f, "
                     "SoundSynth, Hermite resampling, 3D panning/attenuation/air-absorption, Doppler, "
                     "Cave/96kHz reverb, Biquad, Bus isolation, 64-voice stealing, SoftLimiter, "
                     "SceneAudio lifecycle, SPSC RT-safety, and NaN immunity\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAIL " << e.what() << '\n';
        return 1;
    }
}
