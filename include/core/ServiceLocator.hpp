#pragma once
#include <typeindex>
#include <unordered_map>
#include <stdexcept>
namespace sos {
/// Registry scoped to one engine. Services are borrowed and can be supplied by tests.
class ServiceLocator {
    std::unordered_map<std::type_index, void *> services;

  public:
    template <class T> void provide(T &service) {
        services[typeid(T)] = &service;
    }
    template <class T> T &get() const {
        auto it = services.find(typeid(T));
        if (it == services.end()) {
            throw std::logic_error("Requested service is unavailable");
        }
        return *static_cast<T *>(it->second);
    }
};
} // namespace sos
