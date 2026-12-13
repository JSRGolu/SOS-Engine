#pragma once
#include <deque>
#include <mutex>
#include <functional>
namespace sos {
/// Multi-producer FIFO. The owning consumer executes at most its frame budget, outside the lock.
class EventQueue {
    mutable std::mutex mutex;
    std::deque<std::function<void()>> pending;

  public:
    static constexpr std::size_t Capacity = 1225; // Maximum resident tile count.
    void post(std::function<void()>);
    std::size_t dispatch(std::size_t budget);
    std::size_t size() const;
    void clear();
};
} // namespace sos
