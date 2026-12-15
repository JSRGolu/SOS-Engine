#include "scene/ScriptBehavior.hpp"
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
    auto &e = entity();
    if (!e.script)
        return;
    const std::size_t n = e.script->rules.size();
    if (states_.size() != n)
        states_.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        if (!states_[i].initialized) {
            states_[i].initialized = true;
            states_[i].startY = e.transform.position.y;
            if (e.pointLight && e.pointLight->intensity > 0.f)
                states_[i].savedLightIntensity = e.pointLight->intensity;
            else
                states_[i].savedLightIntensity = std::max(0.1f, e.script->rules[i].floatParam);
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
        return in.jump;
    if (iequals(keyName, "E") || iequals(keyName, "Interact"))
        return in.interact;
    if (iequals(keyName, "Fire") || iequals(keyName, "MouseLeft") || iequals(keyName, "Click"))
        return in.fire || in.mouseLeft.pressed;
    if (iequals(keyName, "Camera") || iequals(keyName, "C"))
        return in.cameraToggle;
    if (iequals(keyName, "Epoch") || iequals(keyName, "T"))
        return in.epoch;
    return false;
}

void ScriptBehavior::executeAction(const ScriptRule &rule, RuleState &st, double dt,
                                   bool continuous) {
    auto &e = entity();
    const double scale = continuous ? dt : 1.0;

    switch (rule.action) {
    case ScriptAction::Rotate:
        e.transform.rotation += rule.vecParam * scale;
        e.transform.orientation.reset();
        break;
    case ScriptAction::Translate:
        e.transform.position += rule.vecParam * scale;
        break;
    case ScriptAction::OscillateY:
        st.elapsed += continuous ? dt : double(std::max(0.01f, rule.interval));
        e.transform.position.y =
            st.startY + std::sin(st.elapsed * double(rule.floatParam)) * rule.vecParam.y;
        break;
    case ScriptAction::SetVelocity:
        if (e.body)
            e.body->velocity = rule.vecParam;
        break;
    case ScriptAction::ToggleLight:
        if (e.pointLight) {
            if (e.pointLight->intensity > 0.001f) {
                st.savedLightIntensity = e.pointLight->intensity;
                e.pointLight->intensity = 0.f;
            } else {
                e.pointLight->intensity =
                    st.savedLightIntensity > 0.001f ? st.savedLightIntensity
                                                    : std::max(0.5f, rule.floatParam);
            }
        }
        break;
    case ScriptAction::SetVisible:
        if (e.mesh)
            e.mesh->visible = (rule.floatParam > 0.5f);
        break;
    case ScriptAction::EmitParticles:
        if (e.particles)
            e.particles->emitBurst(unsigned(std::max(1, int(std::lround(rule.floatParam)))));
        break;
    case ScriptAction::PlaySound:
        if (e.audioSource && e.audioSource->clip) {
            auto wt = scene().worldTransform(e, false);
            if (e.audioSource->spatial) {
                scene().audio.playAt(e.audioSource->clip, wt.position, e.audioSource->volume,
                                     e.audioSource->pitch, e.audioSource->minDistance,
                                     e.audioSource->maxDistance, e.audioSource->reverbSend);
            } else {
                scene().audio.playOneShot(e.audioSource->clip, e.audioSource->volume,
                                          e.audioSource->pitch, e.audioSource->bus);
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
    auto &e = entity();
    if (!e.script || !e.script->enabled)
        return;
    ensureStates();
    for (std::size_t i = 0; i < e.script->rules.size(); ++i) {
        const auto &r = e.script->rules[i];
        if (r.enabled && r.trigger == ScriptTrigger::OnStart)
            executeAction(r, states_[i], 0.0, false);
    }
}

void ScriptBehavior::onUpdate(double dt) {
    auto &e = entity();
    if (!e.script || !e.script->enabled)
        return;
    ensureStates();
    for (std::size_t i = 0; i < e.script->rules.size(); ++i) {
        const auto &r = e.script->rules[i];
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
    auto &e = entity();
    if (!e.script || !e.script->enabled)
        return;
    ensureStates();
    for (std::size_t i = 0; i < e.script->rules.size(); ++i) {
        const auto &r = e.script->rules[i];
        if (r.enabled && r.trigger == ScriptTrigger::OnCollisionEnter)
            executeAction(r, states_[i], 0.0, false);
    }
}

void ScriptBehavior::onTriggerEnter(Entity *) {
    auto &e = entity();
    if (!e.script || !e.script->enabled)
        return;
    ensureStates();
    for (std::size_t i = 0; i < e.script->rules.size(); ++i) {
        const auto &r = e.script->rules[i];
        if (r.enabled && r.trigger == ScriptTrigger::OnTriggerEnter)
            executeAction(r, states_[i], 0.0, false);
    }
}

} // namespace sos
