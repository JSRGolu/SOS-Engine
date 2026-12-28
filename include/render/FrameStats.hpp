#pragma once

#include "core/Profile.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace sos {

struct FrameStats {
    double frameMs = 0.0;
    double avgFrameMs = 0.0;
    double fps = 0.0;
    double simMs = 0.0;
    double physicsMs = 0.0;
    double navMs = 0.0;
    double renderCpuMs = 0.0;
    double uiMs = 0.0;
    std::uint32_t drawCalls = 0;
    std::uint32_t triangles = 0;
    std::uint32_t entityCount = 0;
    std::uint32_t renderRebuilds = 0;
    std::uint32_t activeInstances = 0;
    std::uint32_t activeParticles = 0;
    std::uint32_t activeTrails = 0;
    std::uint32_t activeAudioVoices = 0;
    float audioPeakDb = -60.f;
};

/// Rolling 60-frame window & EMA tracker for FrameStats.
class FrameStatsTracker {
  public:
    static constexpr std::size_t kWindowSize = 60;

    void reset() {
        samples_.fill(0.0);
        head_ = 0;
        count_ = 0;
        sumMs_ = 0.0;
        emaMs_ = 0.0;
        hasEma_ = false;
    }

    double recordFrame(double frameMs) {
        const double clamped = std::max(0.0, frameMs);
        if (count_ == kWindowSize) {
            sumMs_ -= samples_[head_];
        } else {
            ++count_;
        }
        samples_[head_] = clamped;
        sumMs_ += clamped;
        head_ = (head_ + 1) % kWindowSize;

        constexpr double kAlpha = 2.0 / double(kWindowSize + 1);
        if (!hasEma_) {
            emaMs_ = clamped;
            hasEma_ = true;
        } else {
            emaMs_ = emaMs_ + kAlpha * (clamped - emaMs_);
        }
        return averageFrameMs();
    }

    double averageFrameMs() const { return count_ > 0 ? (sumMs_ / double(count_)) : 0.0; }

    double emaFrameMs() const { return emaMs_; }

    double averageFps() const {
        const double avg = averageFrameMs();
        return avg > 1e-4 ? (1000.0 / avg) : 0.0;
    }

    std::size_t sampleCount() const { return count_; }

    static void populateFromProfiler(FrameStats &stats,
                                     const FrameProfiler &profiler = FrameProfiler::instance()) {
        stats.simMs = profiler.scopeMs("Scene::tick");
        stats.physicsMs = profiler.scopeMs("JoltWorld::step");
        stats.navMs = profiler.scopeMs("NavMesh::updateCrowd");
        const double hostRender = profiler.scopeMs("Filament::renderScene");
        stats.renderCpuMs =
            hostRender > 0.0 ? hostRender : profiler.scopeMs("Filament::renderSceneToTexture");
        const double hostUi = profiler.scopeMs("GameHost::uiAndHud");
        stats.uiMs = hostUi > 0.0 ? hostUi : profiler.scopeMs("EditorApp::ui");
    }

    FrameStats sample(double frameMs, const FrameProfiler &profiler = FrameProfiler::instance()) {
        FrameStats s;
        s.frameMs = std::max(0.0, frameMs);
        s.avgFrameMs = recordFrame(s.frameMs);
        s.fps = averageFps();
        populateFromProfiler(s, profiler);
        return s;
    }

  private:
    std::array<double, kWindowSize> samples_{};
    std::size_t head_ = 0;
    std::size_t count_ = 0;
    double sumMs_ = 0.0;
    double emaMs_ = 0.0;
    bool hasEma_ = false;
};

} // namespace sos
