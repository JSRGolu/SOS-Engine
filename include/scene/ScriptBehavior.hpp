#pragma once
#include "core/Math.hpp"
#include "scene/Behavior.hpp"
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace sos {

/// Event trigger for zero-dependency data-driven ScriptRule entries.
enum class ScriptTrigger : std::uint8_t {
    OnStart = 0,
    OnUpdate,
    OnTimer,
    OnTriggerEnter,
    OnCollisionEnter,
    OnKeyPressed
};

/// Action executed when a ScriptRule trigger fires.
enum class ScriptAction : std::uint8_t {
    Rotate = 0,     // Adds vecParam * dt (or vecParam on discrete trigger) to transform.rotation
    Translate,      // Adds vecParam * dt (or vecParam on discrete trigger) to transform.position
    OscillateY,     // Sets vertical offset sin(time * floatParam) * vecParam.y around start Y
    SetVelocity,    // Sets RigidBodyComponent velocity = vecParam
    ToggleLight,    // Toggles PointLightComponent intensity between 0 and saved/floatParam
    SetVisible,     // Sets MeshComponent::visible = (floatParam > 0.5f)
    EmitParticles,  // Emits burst of max(1, int(floatParam)) on ParticleEmitterComponent
    PlaySound,      // Plays AudioSourceComponent (or one-shot if attached)
    DestroySelf,    // Destroys owning entity
    LoadScene,      // Calls scene().requestScene(stringParam)
    QuitGame        // Calls scene().requestQuit()
};

struct ScriptRule {
    bool enabled = true;
    ScriptTrigger trigger = ScriptTrigger::OnUpdate;
    ScriptAction action = ScriptAction::Rotate;
    float interval = 1.f;           // Used by OnTimer (seconds)
    std::string keyName = "Space";  // Used by OnKeyPressed ("Space", "E", "F", "Enter", "Escape", "1".."9")
    Vec3 vecParam{0.0, 1.0, 0.0};   // Rotation/translation/velocity/oscillation parameter
    float floatParam = 1.f;         // Frequency, burst count, light intensity, or bool (>0.5)
    std::string stringParam;        // Target scene name or auxiliary label
};

/// Serializable script/behavior attachment on an Entity (pure headless SosCore).
struct ScriptComponent {
    bool enabled = true;
    std::string behaviorId = "ScriptRules";
    std::map<std::string, std::string> properties;
    std::vector<ScriptRule> rules;

    // Runtime-only guard (not serialized): prevents duplicate behavior attachment in Scene::startScripts().
    bool runtimeAttached = false;
};

/// Executes deterministic data-driven ScriptRule entries attached via Entity::script.
class ScriptBehavior : public Behavior {
    struct RuleState {
        double timer = 0.0;
        double startY = 0.0;
        double elapsed = 0.0;
        float savedLightIntensity = 1.f;
        bool initialized = false;
    };
    std::vector<RuleState> states_;

    void ensureStates();
    void executeAction(const ScriptRule &rule, RuleState &st, double dt, bool continuous);
    bool checkKeyPressed(std::string_view keyName) const;

  public:
    using Behavior::onCollisionEnter;
    using Behavior::onCollisionStay;
    void onStart() override;
    void onUpdate(double dt) override;
    void onCollisionEnter(Entity *other) override;
    void onTriggerEnter(Entity *other) override;
};

} // namespace sos
