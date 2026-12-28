#pragma once
#include "core/Math.hpp"
#include "scene/Behavior.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace sos {

struct IdComponent {
    std::uint64_t id = 0;
};

struct TagComponent {
    std::string name;
    bool active = true;
};

struct RelationshipComponent {
    std::uint64_t parent = 0;
    std::vector<std::uint64_t> children;
};

struct BehaviorComponent {
    std::vector<std::unique_ptr<Behavior>> instances;
    BehaviorComponent() = default;
    BehaviorComponent(BehaviorComponent &&) noexcept = default;
    BehaviorComponent &operator=(BehaviorComponent &&) noexcept = default;
    BehaviorComponent(const BehaviorComponent &) = delete;
    BehaviorComponent &operator=(const BehaviorComponent &) = delete;
};

struct PendingDestroyComponent {};

struct GltfModelComponent {
    std::string path;
    int activeClip = 0;
    bool playing = true;
    bool loop = true;
    float speed = 1.0f;
    float time = 0.0f;
    int previousClip = -1;
    float previousTime = 0.0f;
    float blendDuration = 0.2f;
    float blendElapsed = 0.0f;
    bool visible = true;
    bool castsShadow = true;

    void blendToClip(int clip, float duration = 0.2f) {
        if (clip == activeClip)
            return;
        previousClip = activeClip;
        previousTime = time;
        activeClip = clip;
        time = 0.0f;
        blendDuration = duration > 0.0f ? duration : 0.0f;
        blendElapsed = 0.0f;
    }
};

struct CameraComponent {
    bool primary = false;
    float fovDeg = 60.0f;
    float nearPlane = 0.1f;
    float farPlane = 500.0f;
};

struct SkyboxComponent {
    std::string hdriPath;
    float intensity = 1.0f;
    float rotationDeg = 0.0f;
};

} // namespace sos
