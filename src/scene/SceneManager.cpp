#include "scene/SceneManager.hpp"
namespace sos {
void SceneManager::add(std::string title, Factory make) {
    entries.emplace_back(std::move(title), std::move(make));
}
void SceneManager::load(size_t i) {
    auto next = entries.at(i).second();
    if (!next)
        throw std::logic_error("Empty scene factory");
    next->build();
    active = std::move(next);
    selected = i;
    ++generation;
}
Scene &SceneManager::scene() const {
    if (!active)
        throw std::logic_error("No active scene");
    return *active;
}
} // namespace sos
