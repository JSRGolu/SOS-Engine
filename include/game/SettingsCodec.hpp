#pragma once
#include "game/SettingsMenu.hpp"
#include <string>
#include <string_view>

namespace sos {

/// Zero-dependency human-readable INI/key-value persistence for Graphics, Audio, and Controls.
namespace SettingsCodec {

std::string serialize(const GraphicsSettings &gfx, const SettingsAudioState &audio,
                      const InputMap &bindings);

bool parse(std::string_view text, GraphicsSettings &gfx, SettingsAudioState &audio,
           InputMap &bindings);

bool loadFile(const std::string &path, GraphicsSettings &gfx, SettingsAudioState &audio,
              InputMap &bindings);

bool saveFile(const std::string &path, const GraphicsSettings &gfx, const SettingsAudioState &audio,
              const InputMap &bindings);

} // namespace SettingsCodec
} // namespace sos
