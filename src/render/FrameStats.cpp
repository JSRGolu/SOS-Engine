#include "render/FrameStats.hpp"
#include <algorithm>
#include <vector>
namespace sos {
FrameStats::FrameStats(GlFunctions &api) : gl(api) {
    for (auto &set : queries)
        gl.GenQueries(GLsizei(set.size()), set.data());
}
FrameStats::~FrameStats() {
    end();
    for (auto &set : queries)
        gl.DeleteQueries(GLsizei(set.size()), set.data());
}
void FrameStats::beginFrame() {
    end();
    slot = (slot + 1) % Latency;
    // This slot was issued Latency-1 frames ago. Read it only if the GPU has finished.
    for (std::size_t p = 0; p < Passes; ++p) {
        if (!pending[slot][p])
            continue;
        std::uint64_t ready = 0;
        gl.GetQueryObjectui64v(queries[slot][p], QueryResultAvailable, &ready);
        if (!ready)
            continue; // Skip this sample rather than wait; the query is reissued below.
        std::uint64_t ns = 0;
        gl.GetQueryObjectui64v(queries[slot][p], QueryResult, &ns);
        double ms = double(ns) * 1e-6;
        gpu[p] = gpu[p] == 0 ? ms : gpu[p] + (ms - gpu[p]) * .1;
        pending[slot][p] = false;
    }
    lastDrawCalls = drawCalls;
    lastShadowDrawCalls = shadowDrawCalls;
    lastInstancedBatches = instancedBatches;
    lastRenderedInstances = renderedInstances;
    lastRenderedTriangles = renderedTriangles;
    lastCulledEntities = culledEntities;
    lastCulledChunks = culledChunks;
    drawCalls = shadowDrawCalls = instancedBatches = renderedInstances = renderedTriangles =
        culledEntities = culledChunks = 0;
}
void FrameStats::endFrame(double ms) {
    end();
    cpu[next] = ms;
    next = (next + 1) % History;
    samples = std::min(samples + 1, History);
}
void FrameStats::begin(GpuPass pass) {
    end();
    auto p = std::size_t(pass);
    if (pending[slot][p])
        return; // Previous result never became available; keep the old query alive.
    gl.BeginQuery(TimeElapsed, queries[slot][p]);
    active = int(p);
}
void FrameStats::end() {
    if (active < 0)
        return;
    gl.EndQuery(TimeElapsed);
    pending[slot][std::size_t(active)] = true;
    active = -1;
}
double FrameStats::percentile(double q) const {
    if (!samples)
        return 0;
    std::vector<double> sorted(cpu.begin(), cpu.begin() + std::ptrdiff_t(samples));
    auto k = std::size_t(q * double(samples - 1) + .5);
    std::nth_element(sorted.begin(), sorted.begin() + std::ptrdiff_t(k), sorted.end());
    return sorted[k];
}
} // namespace sos
