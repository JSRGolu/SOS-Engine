#pragma once
#include "core/Observer.hpp"
namespace sos {
struct OnEpochChanged {
    unsigned epoch;
};
/// Clocks are absolute, reversible stages. T1 widens tunnels; T2 changes settlement and growth.
class TemporalEngine {
    unsigned stage = 0;

  public:
    Signal<OnEpochChanged> changed;
    unsigned epoch() const {
        return stage;
    }
    void jump(unsigned value);
    void next();
};
} // namespace sos
