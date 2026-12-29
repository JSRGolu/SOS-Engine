#include "scene/ScriptBehavior.hpp"
#include "scene/CharacterControllerComponent.hpp"
#include "scene/Entity.hpp"
#include "scene/Scene.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>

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

} // namespace

void ScriptBehavior::ensureStates() {
    auto e = entity();
    const auto *sc = e.tryGet<ScriptComponent>();
    if (!sc)
        return;
    const std::size_t n = sc->rules.size();
    if (states_.size() != n)
        states_.resize(n);
    const auto *pl = e.tryGet<PointLightComponent>();
    for (std::size_t i = 0; i < n; ++i) {
        if (!states_[i].initialized) {
            states_[i].initialized = true;
            states_[i].startY = e.transform().position.y;
            if (pl && pl->intensity > 0.f)
                states_[i].savedLightIntensity = pl->intensity;
            else
                states_[i].savedLightIntensity = std::max(0.1f, sc->rules[i].floatParam);
        }
    }
}

bool ScriptBehavior::checkKeyPressed(std::string_view keyName) const {
    const auto &in = scene().input;
    if (keyName.empty())
        return false;
    if (in.actionPressed(keyName))
        return true;
    if (iequals(keyName, "Space") || iequals(keyName, "Jump"))
        return in.jump || in.keyPressed(KeyCode::Space);
    if (iequals(keyName, "E") || iequals(keyName, "Interact"))
        return in.interact || in.keyPressed(KeyCode::E);
    if (iequals(keyName, "Fire") || iequals(keyName, "MouseLeft") || iequals(keyName, "Click"))
        return in.fire || in.mouseLeft.pressed;
    if (iequals(keyName, "MouseRight"))
        return in.mouseRight.pressed;
    if (iequals(keyName, "MouseMiddle"))
        return in.mouseMiddle.pressed;
    if (iequals(keyName, "Camera"))
        return in.cameraToggle;
    if (iequals(keyName, "C"))
        return in.cameraToggle || in.keyPressed(KeyCode::C);
    if (iequals(keyName, "Epoch") || iequals(keyName, "T"))
        return in.epoch || in.keyPressed(KeyCode::T);
    if (iequals(keyName, "Enter") || iequals(keyName, "Return"))
        return in.keyPressed(KeyCode::Enter);
    if (iequals(keyName, "Escape") || iequals(keyName, "Esc"))
        return in.keyPressed(KeyCode::Escape);
    if (iequals(keyName, "Shift"))
        return in.keyPressed(KeyCode::LShift) || in.keyPressed(KeyCode::RShift);
    if (iequals(keyName, "LeftShift") || iequals(keyName, "LShift"))
        return in.keyPressed(KeyCode::LShift);
    if (iequals(keyName, "RightShift") || iequals(keyName, "RShift"))
        return in.keyPressed(KeyCode::RShift);
    if (KeyCode kc = parseKeyCode(keyName); kc != KeyCode::Unknown)
        return in.keyPressed(kc);
    return false;
}

void ScriptBehavior::executeAction(const ScriptRule &rule, RuleState &st, double dt,
                                   bool continuous) {
    auto e = entity();
    const float scale = continuous ? float(dt) : 1.0f;

    switch (rule.action) {
    case ScriptAction::Rotate: {
        auto &tr = e.transform();
        tr.rotation += rule.vecParam * scale;
        tr.orientation.reset();
        break;
    }
    case ScriptAction::Translate:
        e.transform().position += rule.vecParam * scale;
        break;
    case ScriptAction::OscillateY:
        st.elapsed += continuous ? dt : double(std::max(0.01f, rule.interval));
        e.transform().position.y =
            float(st.startY + std::sin(st.elapsed * double(rule.floatParam)) * rule.vecParam.y);
        break;
    case ScriptAction::SetVelocity:
        if (auto *rb = e.tryGet<RigidBodyComponent>())
            rb->velocity = rule.vecParam;
        if (auto *cc = e.tryGet<CharacterControllerComponent>()) {
            cc->wishVelocity = rule.vecParam;
            if (rule.vecParam.y > 0.f) {
                cc->velocity.y = rule.vecParam.y;
                cc->jumpSpeed = rule.vecParam.y;
                cc->jumpRequested = true;
            } else if (rule.vecParam.y < 0.f) {
                cc->velocity.y = rule.vecParam.y;
            }
        }
        break;
    case ScriptAction::ToggleLight:
        if (auto *pl = e.tryGet<PointLightComponent>()) {
            if (pl->intensity > 0.001f) {
                st.savedLightIntensity = pl->intensity;
                pl->intensity = 0.f;
            } else {
                pl->intensity =
                    st.savedLightIntensity > 0.001f ? st.savedLightIntensity
                                                    : std::max(0.5f, rule.floatParam);
            }
        }
        break;
    case ScriptAction::SetVisible: {
        const bool vis = (rule.floatParam > 0.5f);
        if (auto *mc = e.tryGet<MeshComponent>())
            mc->visible = vis;
        if (auto *im = e.tryGet<InstancedMeshComponent>())
            im->visible = vis;
        if (auto *gm = e.tryGet<GltfModelComponent>())
            gm->visible = vis;
        break;
    }
    case ScriptAction::EmitParticles:
        if (auto *pt = e.tryGet<ParticleEmitterComponent>())
            pt->emitBurst(unsigned(std::max(1, int(std::lround(rule.floatParam)))));
        break;
    case ScriptAction::PlaySound:
        if (const auto *as = e.tryGet<AudioSourceComponent>(); as && !as->clipPath.empty()) {
            auto wt = scene().worldTransform(e, false);
            if (as->spatial) {
                scene().audio.playAt(as->clipPath, wt.position, as->volume, as->pitch,
                                     as->minDistance, as->maxDistance, as->bus);
            } else {
                scene().audio.playOneShot(as->clipPath, as->volume, as->pitch, as->bus);
            }
        }
        break;
    case ScriptAction::DestroySelf:
        e.destroy();
        break;
    case ScriptAction::LoadScene:
        if (!rule.stringParam.empty())
            scene().requestScene(rule.stringParam);
        break;
    case ScriptAction::QuitGame:
        scene().requestQuit();
        break;
    }
}

void ScriptBehavior::onStart() {
    auto e = entity();
    const auto *sc = e.tryGet<ScriptComponent>();
    if (!sc || !sc->enabled)
        return;
    ensureStates();
    for (std::size_t i = 0; i < sc->rules.size(); ++i) {
        const auto &r = sc->rules[i];
        if (r.enabled && r.trigger == ScriptTrigger::OnStart)
            executeAction(r, states_[i], 0.0, false);
    }
}

void ScriptBehavior::onUpdate(double dt) {
    auto e = entity();
    const auto *sc = e.tryGet<ScriptComponent>();
    if (!sc || !sc->enabled)
        return;
    ensureStates();
    for (std::size_t i = 0; i < sc->rules.size(); ++i) {
        const auto &r = sc->rules[i];
        if (!r.enabled)
            continue;
        auto &st = states_[i];
        if (r.trigger == ScriptTrigger::OnUpdate) {
            executeAction(r, st, dt, true);
        } else if (r.trigger == ScriptTrigger::OnTimer) {
            const double iv = std::max(0.02, double(r.interval));
            st.timer += dt;
            if (st.timer >= iv) {
                st.timer = std::fmod(st.timer, iv);
                executeAction(r, st, dt, false);
            }
        } else if (r.trigger == ScriptTrigger::OnKeyPressed) {
            if (checkKeyPressed(r.keyName))
                executeAction(r, st, dt, false);
        }
    }
}

void ScriptBehavior::onCollisionEnter(Entity *) {
    auto e = entity();
    const auto *sc = e.tryGet<ScriptComponent>();
    if (!sc || !sc->enabled)
        return;
    ensureStates();
    for (std::size_t i = 0; i < sc->rules.size(); ++i) {
        const auto &r = sc->rules[i];
        if (r.enabled && r.trigger == ScriptTrigger::OnCollisionEnter)
            executeAction(r, states_[i], 0.0, false);
    }
}

void ScriptBehavior::onTriggerEnter(Entity *) {
    auto e = entity();
    const auto *sc = e.tryGet<ScriptComponent>();
    if (!sc || !sc->enabled)
        return;
    ensureStates();
    for (std::size_t i = 0; i < sc->rules.size(); ++i) {
        const auto &r = sc->rules[i];
        if (r.enabled && r.trigger == ScriptTrigger::OnTriggerEnter)
            executeAction(r, states_[i], 0.0, false);
    }
}

} // namespace sos
