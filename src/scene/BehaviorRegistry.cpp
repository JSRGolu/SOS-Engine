#include "scene/BehaviorRegistry.hpp"
#include "scene/Entity.hpp"
#include "scene/Scene.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace sos {
namespace {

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

} // namespace

BehaviorRegistry::BehaviorRegistry() { registerBuiltins(); }

BehaviorRegistry &BehaviorRegistry::global() {
    static BehaviorRegistry instance;
    return instance;
}

void BehaviorRegistry::registerBuiltins() {
    registerBehavior("ScriptRules", [](const PropertyMap &) {
        return std::make_unique<ScriptBehavior>();
    });
    registerBehavior("Spinner", [](const PropertyMap &props) {
        return std::make_unique<SpinnerBehavior>(props);
    });
    registerBehavior("Floater", [](const PropertyMap &props) {
        return std::make_unique<FloaterBehavior>(props);
    });
    registerBehavior("ThirdPersonMover", [](const PropertyMap &props) {
        return std::make_unique<ThirdPersonMoverBehavior>(props);
    });
}

void BehaviorRegistry::registerBehavior(std::string id, Factory factory) {
    if (!id.empty() && factory)
        factories_[std::move(id)] = std::move(factory);
}

bool BehaviorRegistry::has(std::string_view id) const {
    return factories_.find(id) != factories_.end();
}

std::vector<std::string> BehaviorRegistry::registeredIds() const {
    std::vector<std::string> out;
    out.reserve(factories_.size());
    for (const auto &[k, _] : factories_)
        out.push_back(k);
    return out;
}

std::unique_ptr<Behavior> BehaviorRegistry::create(std::string_view id,
                                                   const PropertyMap &props) const {
    auto it = factories_.find(id);
    if (it == factories_.end())
        return nullptr;
    return it->second(props);
}

bool BehaviorRegistry::attachToEntity(Entity &entity, ScriptComponent &comp) const {
    auto beh = create(comp.behaviorId.empty() ? "ScriptRules" : comp.behaviorId, comp.properties);
    if (!beh)
        return false;
    entity.attachBehavior(std::move(beh));
    // If a custom C++ behavior is selected AND the entity also has ScriptRules, attach ScriptBehavior too.
    if (comp.behaviorId != "ScriptRules" && !comp.rules.empty())
        entity.attachBehavior(std::make_unique<ScriptBehavior>());
    return true;
}

} // namespace sos
