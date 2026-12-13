#pragma once
#include <algorithm>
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
    template <class Tick> void advance(double dt, Tick tick) {
        accumulated += std::clamp(dt, 0., .2);
        while (accumulated >= step) {
            accumulated -= step;
            tick(step);
        }
    }
};
} // namespace sos
