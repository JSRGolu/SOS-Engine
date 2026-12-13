#pragma once
#include "scene/Scene.hpp"
#include <functional>
namespace sos {
class SceneManager {
  public:
    using Factory = std::function<std::unique_ptr<Scene>()>;
    void add(std::string title, Factory);
    void load(std::size_t index);
    void reset() { load(selected); }
    Scene &scene() const;
    std::size_t index() const { return selected; }
    std::uint64_t revision() const { return generation; }
    const std::string &title() const { return entries.at(selected).first; }
    const std::string &title(std::size_t i) const { return entries.at(i).first; }
    std::size_t count() const { return entries.size(); }

  private:
    std::vector<std::pair<std::string, Factory>> entries;
    std::unique_ptr<Scene> active;
    std::size_t selected = 0;
    std::uint64_t generation = 0;
};
} // namespace sos
