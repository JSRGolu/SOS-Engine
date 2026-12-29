#pragma once
#include "game/UiContext.hpp"
#include <cstdint>
#include <string>
#include <string_view>

namespace sos::ui_detail {

inline constexpr std::uint64_t kFnvOffset = 14695981039346656037ull;
inline constexpr std::uint64_t kFnvPrime = 1099511628211ull;
inline constexpr int kModalLayer = 100;
inline constexpr int kPopupLayer = 110;
inline constexpr int kToastLayer = 150;
inline constexpr int kTooltipLayer = 200;

inline std::uint64_t fnvMix(std::uint64_t h, std::string_view s) {
    for (char c : s) {
        h ^= static_cast<unsigned char>(c);
        h *= kFnvPrime;
    }
    return h;
}

std::string formatSliderValue(float value, const char *fmt, const char *fallbackFmt = "%.2f");

} // namespace sos::ui_detail
