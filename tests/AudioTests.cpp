#include "audio/AudioEngine.hpp"
#include "scene/AudioSourceComponent.hpp"
#include "scene/Scene.hpp"
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

int passed = 0;

void check(bool ok, const char *msg) {
    if (!ok)
        throw std::runtime_error(msg);
    ++passed;
}

void writeTestWav(const std::filesystem::path &path, int sampleRate = 48000, int frames = 4800) {
    std::ofstream f(path, std::ios::binary);
    std::uint32_t dataBytes = std::uint32_t(frames * 2);
    std::uint32_t riffSize = 36 + dataBytes;
    auto u16 = [&](std::uint16_t v) { f.write(reinterpret_cast<const char *>(&v), 2); };
    auto u32 = [&](std::uint32_t v) { f.write(reinterpret_cast<const char *>(&v), 4); };
    f.write("RIFF", 4); u32(riffSize); f.write("WAVE", 4);
    f.write("fmt ", 4); u32(16); u16(1); u16(1); u32(sampleRate);
    u32(sampleRate * 2); u16(2); u16(16);
    f.write("data", 4); u32(dataBytes);
    for (int i = 0; i < frames; ++i) {
        std::int16_t s = std::int16_t(12000.0 * std::sin(2.0 * 3.14159265 * 440.0 * i / sampleRate));
        u16(std::uint16_t(s));
    }
}

struct DummyScene final : sos::Scene {
    void build() override {}
};

} // namespace

int main() {
    using namespace sos;
    try {
        auto tmpDir = std::filesystem::temp_directory_path() / "sos_v2_audio_tests";
        std::error_code ec;
        std::filesystem::remove_all(tmpDir, ec);
        std::filesystem::create_directories(tmpDir, ec);
        auto wavPath = tmpDir / "tone.wav";
        writeTestWav(wavPath);
        std::string wavUtf8 = wavPath.string();

        AudioEngine engine(/*openDevice=*/false);
        check(!engine.isDeviceOpen(), "Headless AudioEngine must not open OS device");

        engine.setBusVolume(AudioBus::Master, 0.8f);
        engine.setBusVolume(AudioBus::Sfx, 0.6f);
        engine.setBusMuted(AudioBus::Ambience, true);
        check(std::abs(engine.busVolume(AudioBus::Master) - 0.8f) < 1e-4f,
              "Master bus volume updates cleanly");
        check(std::abs(engine.busVolume(AudioBus::Sfx) - 0.6f) < 1e-4f,
              "Sfx bus volume updates cleanly");
        check(engine.busMuted(AudioBus::Ambience), "Ambience bus mute state updates cleanly");

        std::uint64_t h2d = engine.playOneShot(wavUtf8, 0.7f, 1.0f, AudioBus::Sfx);
        std::uint64_t h3d = engine.playAt(wavUtf8, {4.0, 0.0, -3.0}, 0.8f, 1.1f, 2.0f, 30.0f);
        check(h2d != 0 && h3d != 0, "miniaudio plays 2D and 3D WAV files headlessly");
        check(engine.telemetry().activeVoices == 2, "AudioEngine tracks active voices");

        engine.playMusic(wavUtf8, 0.5f, 0.0f);
        check(engine.telemetry().activeVoices == 3, "AudioEngine tracks looping music voice");
        engine.stopMusic(0.0f);
        engine.stopHandle(h2d, 0.0f);
        engine.stopHandle(h3d, 0.0f);
        check(engine.telemetry().activeVoices == 0, "Stopping handles & music clears voices");

        DummyScene sc;
        sc.audio.attach(&engine);
        auto emitter = sc.spawn("Emitter", {5.0, 1.0, 0.0});
        AudioSourceComponent asc;
        asc.clipPath = wavUtf8;
        asc.playOnStart = true;
        asc.loop = true;
        asc.spatial = true;
        emitter.emplace<AudioSourceComponent>(std::move(asc));

        sc.audio.sync(sc, 1.0 / 60.0, false);
        check(engine.telemetry().activeVoices == 0,
              "Edit-mode audio.sync(allowPlayOnStart=false) does not trigger playOnStart");

        sc.audio.sync(sc, 1.0 / 60.0, true);
        check(engine.telemetry().activeVoices == 1,
              "Play-mode audio.sync(allowPlayOnStart=true) starts AudioSourceComponent");

        emitter.destroy();
        sc.flushDestroyed();
        sc.audio.sync(sc, 1.0 / 60.0, true);
        check(engine.telemetry().activeVoices == 0,
              "Destroying AudioSourceComponent entity stops its miniaudio sound cleanly");

        sc.audio.detach(0.0f);
        engine.shutdown();
        std::filesystem::remove_all(tmpDir, ec);

        std::cout << "PASS SosAudioTests (" << passed << " checks)\n";
        return 0;
    } catch (const std::exception &ex) {
        std::cerr << "FAIL SosAudioTests: " << ex.what() << "\n";
        return 1;
    }
}
