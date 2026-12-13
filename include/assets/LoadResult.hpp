#pragma once
#include <string>
#include <utility>
namespace sos {
/// Result of loading an external asset from disk or memory without throwing on bad input.
template <class T> struct LoadResult {
    T value{};
    std::string error;
    bool ok() const { return error.empty() && static_cast<bool>(value); }
    explicit operator bool() const { return ok(); }
    static LoadResult success(T v) { return {std::move(v), {}}; }
    static LoadResult failure(std::string msg) { return {{}, std::move(msg)}; }
};
} // namespace sos
