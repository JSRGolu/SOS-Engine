#include "game/SettingsCodec.hpp"
#include "assets/AssetPaths.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace sos::SettingsCodec {
namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())))
        s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
        s.remove_suffix(1);
    return s;
}

bool parseBool(std::string_view v, bool fallback) {
    if (v == "1" || v == "true" || v == "TRUE" || v == "on")
        return true;
    if (v == "0" || v == "false" || v == "FALSE" || v == "off")
        return false;
    return fallback;
}

float parseFloat(std::string_view v, float fallback) {
    try {
        std::size_t pos = 0;
        std::string s(v);
        float out = std::stof(s, &pos);
        if (pos != s.size() || !std::isfinite(out))
            return fallback;
        return out;
    } catch (...) {
        return fallback;
    }
}

int parseInt(std::string_view v, int fallback) {
    try {
        std::size_t pos = 0;
        std::string s(v);
        int out = std::stoi(s, &pos);
        if (pos != s.size())
            return fallback;
        return out;
    } catch (...) {
        return fallback;
    }
}

} // namespace

std::string serialize(const GraphicsSettings &gfx, const SettingsAudioState &audio,
                      const InputMap &bindings) {
    std::ostringstream out;
    out << "[graphics]\n";
    out << "renderScale=" << gfx.renderScale << "\n";
    out << "antialiasing=" << int(gfx.antialiasing) << "\n";
    out << "vsync=" << (gfx.vsync ? 1 : 0) << "\n";
    out << "frameCap=" << gfx.frameCap << "\n";
    out << "dynamicResolution=" << (gfx.dynamicResolution ? 1 : 0) << "\n";
    out << "targetGpuMs=" << gfx.targetGpuMs << "\n";
    out << "depthPrePass=" << (gfx.depthPrePass ? 1 : 0) << "\n";

    out << "\n[audio]\n";
    out << "reverb=" << int(audio.reverb) << "\n";
    for (std::size_t i = 0; i < audioBusCount; ++i) {
        out << "bus" << i << "Volume=" << audio.volumes[i] << "\n";
        out << "bus" << i << "Muted=" << (audio.muted[i] ? 1 : 0) << "\n";
    }

    out << "\n[controls]\n";
    out << "mouseSensitivity=" << bindings.mouseSensitivity << "\n";
    out << "invertLookY=" << (bindings.invertLookY ? 1 : 0) << "\n";
    out << "gamepadDeadzone=" << bindings.gamepadDeadzone << "\n";

    out << "\n[bindings]\n";
    for (const auto &action : bindings.actions()) {
        if (const auto *b = bindings.find(action)) {
            out << action << "=" << b->primary.serialize() << "," << b->secondary.serialize()
                << "," << b->gamepad.serialize() << "\n";
        }
    }
    return out.str();
}

bool parse(std::string_view text, GraphicsSettings &gfx, SettingsAudioState &audio,
           InputMap &bindings) {
    std::string section;
    std::size_t pos = 0;
    bool parsedAny = false;
    while (pos < text.size()) {
        auto nl = text.find('\n', pos);
        if (nl == std::string_view::npos)
            nl = text.size();
        auto line = trim(text.substr(pos, nl - pos));
        pos = nl + 1;
        if (line.empty() || line.front() == '#' || line.front() == ';')
            continue;
        if (line.front() == '[' && line.back() == ']') {
            section = std::string(trim(line.substr(1, line.size() - 2)));
            continue;
        }
        auto eq = line.find('=');
        if (eq == std::string_view::npos)
            continue;
        auto key = trim(line.substr(0, eq));
        auto val = trim(line.substr(eq + 1));
        if (key.empty())
            continue;
        parsedAny = true;

        if (section == "graphics") {
            if (key == "renderScale")
                gfx.renderScale = std::clamp(parseFloat(val, gfx.renderScale), 0.f, 1.f);
            else if (key == "antialiasing")
                gfx.antialiasing = Antialiasing(std::clamp(parseInt(val, int(gfx.antialiasing)), 0, 3));
            else if (key == "vsync")
                gfx.vsync = parseBool(val, gfx.vsync);
            else if (key == "frameCap")
                gfx.frameCap = unsigned(std::clamp(parseInt(val, int(gfx.frameCap)), 0, 500));
            else if (key == "dynamicResolution")
                gfx.dynamicResolution = parseBool(val, gfx.dynamicResolution);
            else if (key == "targetGpuMs")
                gfx.targetGpuMs = std::clamp(parseFloat(val, gfx.targetGpuMs), 4.f, 33.f);
            else if (key == "depthPrePass")
                gfx.depthPrePass = parseBool(val, gfx.depthPrePass);
        } else if (section == "audio") {
            if (key == "reverb")
                audio.reverb = ReverbPreset(std::clamp(parseInt(val, int(audio.reverb)), 0, 4));
            for (std::size_t i = 0; i < audioBusCount; ++i) {
                std::string vk = "bus" + std::to_string(i) + "Volume";
                std::string mk = "bus" + std::to_string(i) + "Muted";
                if (key == vk)
                    audio.volumes[i] = std::clamp(parseFloat(val, audio.volumes[i]), 0.f, 2.f);
                else if (key == mk)
                    audio.muted[i] = parseBool(val, audio.muted[i]);
            }
        } else if (section == "controls") {
            if (key == "mouseSensitivity")
                bindings.mouseSensitivity =
                    std::clamp(parseFloat(val, bindings.mouseSensitivity), 0.1f, 5.f);
            else if (key == "invertLookY")
                bindings.invertLookY = parseBool(val, bindings.invertLookY);
            else if (key == "gamepadDeadzone")
                bindings.gamepadDeadzone =
                    std::clamp(parseFloat(val, bindings.gamepadDeadzone), 0.02f, 0.5f);
        } else if (section == "bindings") {
            auto c1 = val.find(',');
            auto c2 = c1 == std::string_view::npos ? std::string_view::npos : val.find(',', c1 + 1);
            InputBinding b0 = InputBinding::parse(
                trim(c1 == std::string_view::npos ? val : val.substr(0, c1)));
            InputBinding b1 =
                c1 == std::string_view::npos
                    ? InputBinding{}
                    : InputBinding::parse(trim(c2 == std::string_view::npos
                                                   ? val.substr(c1 + 1)
                                                   : val.substr(c1 + 1, c2 - c1 - 1)));
            InputBinding b2 = c2 == std::string_view::npos
                                  ? InputBinding{}
                                  : InputBinding::parse(trim(val.substr(c2 + 1)));
            bindings.bind(std::string(key), b0, b2, b1);
        }
    }
    return parsedAny;
}

bool loadFile(const std::string &path, GraphicsSettings &gfx, SettingsAudioState &audio,
              InputMap &bindings) {
    if (path.empty())
        return false;
    auto fsPath = AssetPaths::utf8ToPath(path);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(fsPath, ec) || ec)
        return false;
    auto fsz = std::filesystem::file_size(fsPath, ec);
    constexpr std::uintmax_t kMaxSettingsBytes = 1024ull * 1024ull;
    if (ec || fsz > kMaxSettingsBytes)
        return false;
    std::ifstream in(fsPath, std::ios::binary);
    if (!in)
        return false;
    std::string text(static_cast<std::size_t>(fsz), '\0');
    if (fsz > 0 && !in.read(text.data(), static_cast<std::streamsize>(fsz)))
        return false;
    if (text.size() >= 3 && std::uint8_t(text[0]) == 0xEF && std::uint8_t(text[1]) == 0xBB &&
        std::uint8_t(text[2]) == 0xBF)
        text.erase(0, 3);
    return parse(text, gfx, audio, bindings);
}

bool saveFile(const std::string &path, const GraphicsSettings &gfx, const SettingsAudioState &audio,
              const InputMap &bindings) {
    if (path.empty())
        return false;
    std::ofstream out(path, std::ios::trunc);
    if (!out)
        return false;
    out << serialize(gfx, audio, bindings);
    return bool(out);
}

} // namespace sos::SettingsCodec
