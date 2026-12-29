#pragma once
#include <algorithm>
#include <cmath>
namespace sos {
/// A stalled render frame may contribute at most twelve 60 Hz simulation steps.
class FixedClock {
    double accumulated = 0;

  public:
    static constexpr double step = 1. / 60.;
    void reset() {
        accumulated = 0;
    }
    /// Fraction of the next 60 Hz step already elapsed, in [0, 1). Used to interpolate rendering.
    double alpha() const { return accumulated / step; }
    template <class Tick> int advance(double dt, Tick tick) {
        if (!std::isfinite(dt) || dt < 0.0)
            return 0;
        accumulated += std::clamp(dt, 0., .2);
        int steps = 0;
        while (accumulated >= step) {
            accumulated -= step;
            tick(step);
            ++steps;
        }
        return steps;
    }
};
} // namespace sos
