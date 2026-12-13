#pragma once
#include "render/GlFunctions.hpp"
#include <array>
#include <cstddef>
namespace sos {
enum class GpuPass { Shadow, Scene, Present, Hud, Count };
/// CPU frame-time percentiles plus per-pass GPU times from double-buffered timer queries.
/// Results are read a few frames late and only when available, so measuring never stalls.
class FrameStats {
    static constexpr std::size_t History = 240, Latency = 4, Passes = std::size_t(GpuPass::Count);
    GlFunctions &gl;
    std::array<double, History> cpu{};
    std::size_t samples = 0, next = 0;
    std::array<std::array<GLuint, Passes>, Latency> queries{};
    std::array<std::array<bool, Passes>, Latency> pending{};
    std::array<double, Passes> gpu{};
    std::size_t slot = 0;
    int active = -1;
    double percentile(double) const;

  public:
    unsigned drawCalls = 0, lastDrawCalls = 0;
    unsigned shadowDrawCalls = 0, lastShadowDrawCalls = 0;
    unsigned instancedBatches = 0, lastInstancedBatches = 0;
    unsigned renderedInstances = 0, lastRenderedInstances = 0;
    unsigned renderedTriangles = 0, lastRenderedTriangles = 0;
    unsigned culledEntities = 0, lastCulledEntities = 0;
    unsigned culledChunks = 0, lastCulledChunks = 0;
    std::size_t targetBytes = 0;
    explicit FrameStats(GlFunctions &);
    ~FrameStats();
    FrameStats(const FrameStats &) = delete;
    FrameStats &operator=(const FrameStats &) = delete;
    /// Collects finished queries from earlier frames and starts a new frame.
    void beginFrame();
    /// Records this frame's CPU time in milliseconds.
    void endFrame(double cpuMilliseconds);
    /// Timer queries cannot nest. Starting a pass ends any pass still open.
    void begin(GpuPass);
    void end();
    double medianMs() const { return percentile(.5); }
    double p95Ms() const { return percentile(.95); }
    /// Smoothed GPU time of a pass in milliseconds; 0 before the first result arrives.
    double gpuMs(GpuPass p) const { return gpu[std::size_t(p)]; }
    std::size_t sampleCount() const { return samples; }
};
} // namespace sos
