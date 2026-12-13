#pragma once
#include <span>
#include <vector>
#include <stdexcept>
namespace sos {
/// Active objects occupy a dense prefix. Releasing a slot swaps in the last live object.
/// Inactive slots retain their vector capacity and are explicitly initialized on acquisition.
template <class T> class ObjectPool {
    std::vector<T> slots;
    std::size_t active = 0, limit;

  public:
    explicit ObjectPool(std::size_t capacity) : limit(capacity) {
        slots.reserve(capacity);
    }
    T &acquire() {
        if (active == limit) {
            throw std::length_error("Pool capacity exceeded");
        }
        if (active == slots.size()) {
            slots.emplace_back();
        }
        return slots[active++];
    }
    void release(std::size_t index) {
        if (index >= active) {
            throw std::out_of_range("Inactive pool slot");
        }
        --active;
        if (index != active) {
            std::swap(slots[index], slots[active]);
        }
    }
    void clear() {
        active = 0;
    }
    std::size_t size() const {
        return active;
    }
    bool full() const {
        return active == limit;
    }
    std::span<T> live() {
        return {slots.data(), active};
    }
    std::span<const T> live() const {
        return {slots.data(), active};
    }
};
} // namespace sos
