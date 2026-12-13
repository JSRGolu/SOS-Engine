#include "core/EventQueue.hpp"
#include <algorithm>
#include <stdexcept>
namespace sos {
void EventQueue::post(std::function<void()> fn) {
    std::lock_guard lock(mutex);
    if (pending.size() == Capacity) throw std::length_error("Event queue full");
    pending.push_back(std::move(fn));
}
std::size_t EventQueue::size() const {
    std::lock_guard lock(mutex);
    return pending.size();
}
void EventQueue::clear() {
    // Captured owners may post during destruction. Release them outside the mutex.
    decltype(pending) discarded;
    std::lock_guard lock(mutex);
    discarded.swap(pending);
}
std::size_t EventQueue::dispatch(std::size_t budget) {
    auto count = std::min(size(), budget);
    std::size_t done = 0;
    while (done < count) {
        std::function<void()> fn;
        {
            std::lock_guard lock(mutex);
            if (pending.empty()) {
                break;
            }
            fn = std::move(pending.front());
            pending.pop_front();
        }
        fn();
        ++done;
    }
    return done;
}
} // namespace sos
