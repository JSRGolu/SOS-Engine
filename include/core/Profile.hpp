#pragma once

#include <chrono>
#include <cstdint>
#include <mutex>
#include <string_view>
#include <vector>

namespace sos {

struct ProfileScopeSample {
    std::string_view name;
    double totalMs = 0.0;
    std::uint32_t calls = 0;
};

/// Zero-dependency, thread-safe, low-overhead per-frame CPU profiler.
/// Steady-state scope recording performs zero heap allocations once scopes are registered.
class FrameProfiler {
  public:
    using Clock = std::chrono::steady_clock;

    static FrameProfiler &instance() {
        static FrameProfiler inst;
        return inst;
    }

    void beginFrame() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!frameActive_) {
            frameStart_ = Clock::now();
            frameActive_ = true;
        }
    }

    void endFrame() {
        const auto now = Clock::now();
        std::lock_guard<std::mutex> lock(mutex_);
        if (frameActive_) {
            lastFrameMs_ = std::chrono::duration<double, std::milli>(now - frameStart_).count();
        } else {
            lastFrameMs_ = 0.0;
        }
        frameStart_ = now;
        frameActive_ = true;
        lastScopes_.assign(activeScopes_.begin(), activeScopes_.end());
        activeScopes_.clear();
        ++frameIndex_;
    }

    void recordScope(std::string_view name, double ms) {
        if (name.empty())
            return;
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto &s : activeScopes_) {
            if (s.name.size() == name.size() && (s.name.data() == name.data() || s.name == name)) {
                s.totalMs += ms;
                ++s.calls;
                return;
            }
        }
        activeScopes_.push_back(ProfileScopeSample{name, ms, 1u});
    }

    std::vector<ProfileScopeSample> lastFrameScopes() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return lastScopes_;
    }

    double scopeMs(std::string_view name) const {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto &s : lastScopes_) {
            if (s.name.size() == name.size() && (s.name.data() == name.data() || s.name == name))
                return s.totalMs;
        }
        return 0.0;
    }

    std::uint32_t scopeCalls(std::string_view name) const {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto &s : lastScopes_) {
            if (s.name.size() == name.size() && (s.name.data() == name.data() || s.name == name))
                return s.calls;
        }
        return 0u;
    }

    double lastFrameMs() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return lastFrameMs_;
    }

    std::uint64_t frameIndex() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return frameIndex_;
    }

    void reset() {
        std::lock_guard<std::mutex> lock(mutex_);
        activeScopes_.clear();
        lastScopes_.clear();
        lastFrameMs_ = 0.0;
        frameIndex_ = 0;
        frameActive_ = false;
    }

  private:
    FrameProfiler() {
        activeScopes_.reserve(64);
        lastScopes_.reserve(64);
    }

    mutable std::mutex mutex_;
    std::vector<ProfileScopeSample> activeScopes_;
    std::vector<ProfileScopeSample> lastScopes_;
    Clock::time_point frameStart_{};
    double lastFrameMs_ = 0.0;
    std::uint64_t frameIndex_ = 0;
    bool frameActive_ = false;
};

class ScopedProfileZone {
  public:
    explicit ScopedProfileZone(std::string_view name) noexcept
        : name_(name), start_(FrameProfiler::Clock::now()) {}
    ~ScopedProfileZone() {
        const auto end = FrameProfiler::Clock::now();
        const double ms = std::chrono::duration<double, std::milli>(end - start_).count();
        FrameProfiler::instance().recordScope(name_, ms);
    }
    ScopedProfileZone(const ScopedProfileZone &) = delete;
    ScopedProfileZone &operator=(const ScopedProfileZone &) = delete;

  private:
    std::string_view name_;
    FrameProfiler::Clock::time_point start_;
};

} // namespace sos

#if defined(TRACY_ENABLE)
#include <tracy/Tracy.hpp>
#define SOS_PROFILE_FRAME() FrameMark
#define SOS_PROFILE_SCOPE() ZoneScoped
#define SOS_PROFILE_SCOPE_N(name) ZoneScopedN(name)
#else
#define SOS_PROFILE_CONCAT_IMPL(a, b) a##b
#define SOS_PROFILE_CONCAT(a, b) SOS_PROFILE_CONCAT_IMPL(a, b)
#define SOS_PROFILE_FRAME() ::sos::FrameProfiler::instance().endFrame()
#define SOS_PROFILE_SCOPE() SOS_PROFILE_SCOPE_N(__func__)
#define SOS_PROFILE_SCOPE_N(name)                                                                  \
    ::sos::ScopedProfileZone SOS_PROFILE_CONCAT(_sos_prof_zone_, __COUNTER__)(name)
#endif
