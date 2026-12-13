#pragma once
#include "assets/LoadResult.hpp"
#include "audio/AudioClip.hpp"
#include <cstdint>
#include <filesystem>
#include <span>
namespace sos {
/// Built-in zero-dependency WAV decoder (PCM 8/16/24/32-bit int and 32-bit IEEE float,
/// mono or stereo, any sample rate). Never throws on corrupt or unsupported files.
class AudioLoader {
  public:
    static LoadResult<AudioClipPtr> load(const std::filesystem::path &path);
    static LoadResult<AudioClipPtr> loadWav(const std::filesystem::path &path);
    static LoadResult<AudioClipPtr> loadWavMemory(std::span<const std::uint8_t> bytes);
};
} // namespace sos
