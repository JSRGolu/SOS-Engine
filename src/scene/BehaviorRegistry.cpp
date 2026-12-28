#include "scene/BehaviorRegistry.hpp"
#include "ai/NavAgentComponent.hpp"
#include "scene/CharacterControllerComponent.hpp"
#include "scene/Entity.hpp"
#include "scene/Scene.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace sos {
namespace {

bool iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    }
    return true;
}

double propDouble(const BehaviorRegistry::PropertyMap &props, const char *key, double fallback) {
    auto it = props.find(key);
    if (it == props.end() || it->second.empty())
        return fallback;
    char *end = nullptr;
    double v = std::strtod(it->second.c_str(), &end);
    return (end != it->second.c_str() && std::isfinite(v)) ? v : fallback;
}

class SpinnerBehavior : public Behavior {
    Vec3 speed_;

  public:
    explicit SpinnerBehavior(const BehaviorRegistry::PropertyMap &props)
        : speed_{float(propDouble(props, "speedX", 0.0)),
                 float(propDouble(props, "speedY", 1.2)),
                 float(propDouble(props, "speedZ", 0.0))} {}
    void onUpdate(double dt) override {
        auto e = entity();
        auto &tr = e.transform();
        tr.rotation += speed_ * float(dt);
        tr.orientation.reset();
    }
};

class FloaterBehavior : public Behavior {
    double amplitude_ = 0.35;
    double frequency_ = 2.0;
    double baseY_ = 0.0;
    double elapsed_ = 0.0;

  public:
    explicit FloaterBehavior(const BehaviorRegistry::PropertyMap &props)
        : amplitude_(propDouble(props, "amplitude", 0.35)),
          frequency_(propDouble(props, "frequency", 2.0)) {}
    void onStart() override { baseY_ = entity().transform().position.y; }
    void onUpdate(double dt) override {
        elapsed_ += dt;
        entity().transform().position.y =
            float(baseY_ + std::sin(elapsed_ * frequency_) * amplitude_);
    }
};

class ThirdPersonMoverBehavior : public Behavior {
    double moveSpeed_ = 6.5;
    double jumpSpeed_ = 7.0;

  public:
    explicit ThirdPersonMoverBehavior(const BehaviorRegistry::PropertyMap &props)
        : moveSpeed_(propDouble(props, "moveSpeed", 6.5)),
          jumpSpeed_(propDouble(props, "jumpSpeed", 7.0)) {}
    void onFixedUpdate(double dt) override {
        auto e = entity();
        const auto &in = scene().input;
        const float mx = float(in.movement.right + in.gamepadMoveX);
        const float mz = float(in.movement.forward + in.gamepadMoveY);
        Vec3 fwd = scene().rig.camera.forward();
        fwd.y = 0.f;
        fwd = unit(fwd, {0.f, 0.f, -1.f});
        Vec3 rgt = unit(cross(fwd, {0.f, 1.f, 0.f}), {1.f, 0.f, 0.f});
        Vec3 wish = rgt * mx + fwd * mz;
        const float len = length(wish);
        if (len > 1.f)
            wish = wish * (1.f / len);

        if (auto *rb = e.tryGet<RigidBodyComponent>()) {
            rb->velocity.x = float(wish.x * moveSpeed_);
            rb->velocity.z = float(wish.z * moveSpeed_);
            if (in.jump && std::abs(rb->velocity.y) < 0.08f)
                rb->velocity.y = float(jumpSpeed_);
        } else {
            e.transform().position += wish * float(moveSpeed_ * dt);
        }
    }
};

class CharacterMoverBehavior : public Behavior {
    float moveSpeed_ = 6.5f;
    float jumpSpeed_ = 7.0f;

  public:
    explicit CharacterMoverBehavior(const BehaviorRegistry::PropertyMap &props) {
        PropertyBag bag{&props};
        moveSpeed_ = bag.getFloat("moveSpeed", 6.5f);
        jumpSpeed_ = bag.getFloat("jumpSpeed", 7.0f);
    }
    void onFixedUpdate(double dt) override {
        auto e = entity();
        const auto &in = scene().input;
        const float mx = float(in.movement.right + in.gamepadMoveX);
        const float mz = float(in.movement.forward + in.gamepadMoveY);
        Vec3 fwd = scene().rig.camera.forward();
        fwd.y = 0.f;
        fwd = unit(fwd, {0.f, 0.f, -1.f});
        Vec3 rgt = unit(cross(fwd, {0.f, 1.f, 0.f}), {1.f, 0.f, 0.f});
        Vec3 wish = rgt * mx + fwd * mz;
        const float len = length(wish);
        if (len > 1.f)
            wish = wish * (1.f / len);

        if (auto *cc = e.tryGet<CharacterControllerComponent>()) {
            cc->wishVelocity = wish * moveSpeed_;
            cc->jumpSpeed = jumpSpeed_;
            if (in.jump)
                cc->jumpRequested = true;
        } else {
            e.transform().position += wish * float(moveSpeed_ * dt);
        }
    }
};

class PatrolAgentBehavior : public Behavior {
    Vec3 home_{0.f, 0.f, 0.f};
    Vec3 waypoint_{4.f, 0.f, 0.f};
    bool headingOut_ = true;

  public:
    explicit PatrolAgentBehavior(const BehaviorRegistry::PropertyMap &props) {
        PropertyBag bag{&props};
        waypoint_ = bag.getVec3("waypoint", {4.f, 0.f, 0.f});
    }
    void onStart() override {
        home_ = entity().transform().position;
        if (auto *na = entity().tryGet<NavAgentComponent>())
            na->setDestination(waypoint_);
    }
    void onFixedUpdate(double) override {
        auto e = entity();
        auto *na = e.tryGet<NavAgentComponent>();
        if (!na)
            return;
        Vec3 dst = headingOut_ ? waypoint_ : home_;
        if (length(e.transform().position - dst) < 0.75f) {
            headingOut_ = !headingOut_;
            na->setDestination(headingOut_ ? waypoint_ : home_);
        }
    }
};

} // namespace

float PropertyBag::getFloat(std::string_view key, float fallback) const {
    if (!map) return fallback;
    auto it = map->find(std::string(key));
    if (it == map->end() || it->second.empty()) return fallback;
    char *end = nullptr;
    double v = std::strtod(it->second.c_str(), &end);
    return (end != it->second.c_str() && std::isfinite(v)) ? float(v) : fallback;
}

int PropertyBag::getInt(std::string_view key, int fallback) const {
    if (!map) return fallback;
    auto it = map->find(std::string(key));
    if (it == map->end() || it->second.empty()) return fallback;
    char *end = nullptr;
    long v = std::strtol(it->second.c_str(), &end, 10);
    return (end != it->second.c_str()) ? int(v) : fallback;
}

bool PropertyBag::getBool(std::string_view key, bool fallback) const {
    if (!map) return fallback;
    auto it = map->find(std::string(key));
    if (it == map->end() || it->second.empty()) return fallback;
    std::string_view val = it->second;
    if (iequals(val, "true") || val == "1" || iequals(val, "yes") || iequals(val, "on"))
        return true;
    if (iequals(val, "false") || val == "0" || iequals(val, "no") || iequals(val, "off"))
        return false;
    return fallback;
}

std::string PropertyBag::getString(std::string_view key, std::string_view fallback) const {
    if (!map) return std::string(fallback);
    auto it = map->find(std::string(key));
    return (it != map->end()) ? it->second : std::string(fallback);
}

Vec3 PropertyBag::getVec3(std::string_view key, Vec3 fallback) const {
    if (!map) return fallback;
    auto it = map->find(std::string(key));
    if (it == map->end() || it->second.empty()) return fallback;
    const char *p = it->second.c_str();
    char *end = nullptr;
    auto skipSep = [](const char *s) {
        while (*s == ' ' || *s == '\t' || *s == ',')
            ++s;
        return s;
    };
    float x = std::strtof(p, &end);
    if (end == p) return fallback;
    p = skipSep(end);
    float y = std::strtof(p, &end);
    if (end == p) return fallback;
    p = skipSep(end);
    float z = std::strtof(p, &end);
    if (end == p) return fallback;
    return {x, y, z};
}

BehaviorRegistry::BehaviorRegistry() { registerBuiltins(); }

BehaviorRegistry &BehaviorRegistry::global() {
    static BehaviorRegistry instance;
    return instance;
}

void BehaviorRegistry::registerBuiltins() {
    registerBehavior("ScriptRules", [](const PropertyMap &) {
        return std::make_unique<ScriptBehavior>();
    });
    registerBehavior(
        "Spinner",
        [](const PropertyMap &props) { return std::make_unique<SpinnerBehavior>(props); },
        {{"speedX", "0.0"}, {"speedY", "1.2"}, {"speedZ", "0.0"}});
    registerBehavior(
        "Floater",
        [](const PropertyMap &props) { return std::make_unique<FloaterBehavior>(props); },
        {{"amplitude", "0.35"}, {"frequency", "2.0"}});
    registerBehavior(
        "ThirdPersonMover",
        [](const PropertyMap &props) { return std::make_unique<ThirdPersonMoverBehavior>(props); },
        {{"moveSpeed", "6.5"}, {"jumpSpeed", "7.0"}});
    registerBehavior(
        "CharacterMover",
        [](const PropertyMap &props) { return std::make_unique<CharacterMoverBehavior>(props); },
        {{"moveSpeed", "6.5"}, {"jumpSpeed", "7.0"}});
    registerBehavior(
        "PatrolAgent",
        [](const PropertyMap &props) { return std::make_unique<PatrolAgentBehavior>(props); },
        {{"waypoint", "4, 0, 0"}});
}

void BehaviorRegistry::registerBehavior(std::string id, Factory factory, PropertyMap defaultProps) {
    if (!id.empty() && factory)
        entries_[std::move(id)] = Entry{std::move(factory), std::move(defaultProps)};
}

bool BehaviorRegistry::has(std::string_view id) const {
    return entries_.find(id) != entries_.end();
}

std::vector<std::string> BehaviorRegistry::registeredIds() const {
    std::vector<std::string> out;
    out.reserve(entries_.size());
    for (const auto &[k, _] : entries_)
        out.push_back(k);
    return out;
}

BehaviorRegistry::PropertyMap BehaviorRegistry::defaultProperties(std::string_view id) const {
    auto it = entries_.find(id);
    return it == entries_.end() ? PropertyMap{} : it->second.defaultProps;
}

std::unique_ptr<Behavior> BehaviorRegistry::create(std::string_view id,
                                                   const PropertyMap &props) const {
    auto it = entries_.find(id);
    if (it == entries_.end())
        return nullptr;
    return it->second.factory(props);
}

bool BehaviorRegistry::attachToEntity(Entity &entity, ScriptComponent &comp) const {
    const std::string_view resolvedId =
        comp.behaviorId.empty() ? std::string_view("ScriptRules") : std::string_view(comp.behaviorId);
    auto beh = create(resolvedId, comp.properties);
    if (!beh)
        return false;
    entity.attachBehavior(std::move(beh));
    // If a custom C++ behavior is selected AND the entity also has ScriptRules, attach ScriptBehavior too.
    if (resolvedId != "ScriptRules" && !comp.rules.empty())
        entity.attachBehavior(std::make_unique<ScriptBehavior>());
    comp.runtimeAttached = true;
    return true;
}

} // namespace sos
