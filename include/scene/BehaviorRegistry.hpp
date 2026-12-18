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

/// Typed view over BehaviorRegistry::PropertyMap for ergonomic pure-C++20 scripting.
struct PropertyBag {
    const std::map<std::string, std::string> *map = nullptr;

    float getFloat(std::string_view key, float fallback = 0.f) const;
    int getInt(std::string_view key, int fallback = 0) const;
    bool getBool(std::string_view key, bool fallback = false) const;
    std::string getString(std::string_view key, std::string_view fallback = {}) const;
    Vec3 getVec3(std::string_view key, Vec3 fallback = {}) const;
};

/// Maps string behavior IDs + property bags to concrete Behavior factories (pure SosCore).
/// Includes built-in behaviors ("ScriptRules", "Spinner", "Floater", "ThirdPersonMover",
/// "CharacterMover", "PatrolAgent") and allows games/exported C++ projects to register
/// custom C++ Behavior subclasses via SOS_REGISTER_BEHAVIOR(Name, ClassName).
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

namespace detail {
struct BehaviorAutoRegistrar {
    BehaviorAutoRegistrar(const char *id, BehaviorRegistry::Factory factory) {
        BehaviorRegistry::global().registerBehavior(id, std::move(factory));
    }
};
} // namespace detail

} // namespace sos

/// Self-registers a C++ Behavior subclass at static initialization time.
/// ClassName may accept `const sos::BehaviorRegistry::PropertyMap&` or be default-constructible.
#define SOS_REGISTER_BEHAVIOR(Name, ClassName)                                                     \
    static const ::sos::detail::BehaviorAutoRegistrar _sos_reg_##ClassName(                        \
        Name, [](const ::sos::BehaviorRegistry::PropertyMap &props)                                \
                  -> std::unique_ptr<::sos::Behavior> {                                            \
            if constexpr (std::is_constructible_v<ClassName,                                       \
                                                  const ::sos::BehaviorRegistry::PropertyMap &>) { \
                return std::make_unique<ClassName>(props);                                         \
            } else {                                                                               \
                (void)props;                                                                       \
                return std::make_unique<ClassName>();                                              \
            }                                                                                      \
        })
