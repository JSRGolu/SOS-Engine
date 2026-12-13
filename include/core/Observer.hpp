#pragma once
#include <functional>
#include <map>
#include <memory>
#include <vector>
#include <utility>
namespace sos {
/// Move-only subscription disconnects safely even when the subject has already gone away.
class Subscription {
    std::function<void()> disconnect;

  public:
    explicit Subscription(std::function<void()> fn = {}) : disconnect(std::move(fn)) {}
    Subscription(Subscription &&other) noexcept : disconnect(std::exchange(other.disconnect, {})) {}
    Subscription &operator=(Subscription &&other) noexcept {
        if (this != &other) {
            if (disconnect)
                disconnect();
            disconnect = std::exchange(other.disconnect, {});
        }
        return *this;
    }
    Subscription(const Subscription &) = delete;
    Subscription &operator=(const Subscription &) = delete;
    ~Subscription() {
        if (disconnect) {
            disconnect();
        }
    }
};
/// Main-thread typed notification. A snapshot of IDs permits disconnecting during dispatch.
template <class Event> class Signal {
    using Callback = std::function<void(const Event &)>;
    using Slots = std::map<std::size_t, std::shared_ptr<Callback>>;
    std::shared_ptr<Slots> slots = std::make_shared<Slots>();
    std::size_t next = 0;

  public:
    Signal() = default;
    Signal(const Signal &) = delete;
    Subscription observe(std::function<void(const Event &)> fn) {
        auto id = next++;
        slots->emplace(id, std::make_shared<Callback>(std::move(fn)));
        return Subscription([w = std::weak_ptr<Slots>(slots), id] {
            if (auto s = w.lock()) {
                s->erase(id);
            }
        });
    }
    void notify(const Event &e) const {
        auto liveSlots = slots;
        std::vector<std::size_t> ids;
        ids.reserve(liveSlots->size());
        for (auto &[id, fn] : *liveSlots) {
            ids.push_back(id);
        }
        for (auto id : ids) {
            auto it = liveSlots->find(id);
            if (it != liveSlots->end()) {
                auto callback = it->second;
                (*callback)(e);
            }
        }
    }
};
} // namespace sos
