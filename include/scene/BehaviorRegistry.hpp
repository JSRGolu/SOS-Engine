#pragma once
#include "scene/Behavior.hpp"
#include "scene/ScriptBehavior.hpp"
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace sos {
class Entity;
class Scene;

/// Maps string behavior IDs + property bags to concrete Behavior factories (pure SosCore).
/// Includes built-in behaviors ("ScriptRules", "Spinner", "Floater", "ThirdPersonMover") and
/// allows games/exported C++ projects to register custom C++ Behavior subclasses.
class BehaviorRegistry {
  public:
    using PropertyMap = std::map<std::string, std::string>;
    using Factory = std::function<std::unique_ptr<Behavior>(const PropertyMap &)>;

    BehaviorRegistry();

    /// Process-wide default registry pre-populated with built-in engine behaviors.
    static BehaviorRegistry &global();

    void registerBehavior(std::string id, Factory factory);
    bool has(std::string_view id) const;
    std::vector<std::string> registeredIds() const;

    std::unique_ptr<Behavior> create(std::string_view id, const PropertyMap &props = {}) const;

    /// Attaches the behavior named by `comp.behaviorId` onto `entity` (returns true on success).
    bool attachToEntity(Entity &entity, ScriptComponent &comp) const;

  private:
    std::map<std::string, Factory, std::less<>> factories_;
    void registerBuiltins();
};

} // namespace sos
