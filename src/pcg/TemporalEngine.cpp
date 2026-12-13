#include "pcg/TemporalEngine.hpp"
namespace sos {
void TemporalEngine::jump(unsigned value) {
    if (stage == value % 3) {
        return;
    }
    stage = value % 3;
    changed.notify({stage});
}
void TemporalEngine::next() {
    jump(stage + 1);
}
} // namespace sos
