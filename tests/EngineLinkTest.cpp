#include "audio/AudioDevice.hpp"
#include "audio/AudioMixer.hpp"
#include "game/GameHost.hpp"
#include "render/FrameSize.hpp"
#include "render/GraphicsSettings.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {
void check(bool ok, const char *msg) {
    if (!ok)
        throw std::runtime_error(msg);
}
} // namespace

int main() {
    using namespace sos;

    // Verify AudioMixer & AudioDevice have small stack footprint (Windows 1 MB stack safety).
    static_assert(sizeof(AudioMixer) <= 4096, "AudioMixer must stay lightweight on the stack");
    static_assert(sizeof(AudioDevice) <= 4096, "AudioDevice must stay lightweight on the stack");

    // Verify SosEngineLib platform backends compile, link, and construct cleanly headless.
    AudioDevice device(/*openOutput=*/false, 48000);
    check(!device.isOutputOpen(), "Headless AudioDevice must not open OS output");
    check(device.sampleRate() == 48000, "AudioDevice reports configured sample rate");

    // Verify NOMINMAX / std::max hygiene with SosEngineLib headers included.
    GraphicsSettings gs;
    check(std::max(gs.width, gs.height) >= 740u, "Default GraphicsSettings window size valid");
    auto frame = FrameSize::make({1280, 720}, {2560, 1440}, gs.resolvedScale(2.0));
    check(frame.contentScale == 2.0, "FrameSize computes 2x Retina content scale");
    check(frame.scene.x > 0 && frame.scene.y > 0, "FrameSize computes positive scene extents");

    // Ensure GameHost symbol is linked from SosEngineLib without opening a window.
    GameHost host{gs};
    (void)host;

    std::cout << "PASS Engine link & stack-footprint checks\n";
    return 0;
}
