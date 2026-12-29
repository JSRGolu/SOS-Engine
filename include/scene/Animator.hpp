#pragma once
#include "scene/Behavior.hpp"
#include "scene/Entity.hpp"
#include <algorithm>
#include <cmath>
#include <vector>
namespace sos {
enum class Ease { Linear, SmoothStep, EaseInOut };
enum class Playback { Loop, PingPong, Once };

struct Keyframe {
    double time = 0;
    Vec3 value{};
};

/// Evaluates a sorted keyframe track with selectable easing and looping.
struct KeyframeTrack {
    std::vector<Keyframe> keys;
    Ease ease = Ease::SmoothStep;
    Playback mode = Playback::Loop;

    bool empty() const { return keys.empty(); }
    double duration() const { return keys.empty() ? 0. : keys.back().time; }
    Vec3 evaluate(double t) const {
        if (keys.empty())
            return {};
        if (keys.size() == 1 || duration() <= 1e-9)
            return keys.front().value;
        double dur = duration();
        if (mode == Playback::Loop) {
            t = std::fmod(t, dur);
            if (t < 0)
                t += dur;
        } else if (mode == Playback::PingPong) {
            double cycle = std::fmod(t, 2 * dur);
            if (cycle < 0)
                cycle += 2 * dur;
            t = cycle <= dur ? cycle : (2 * dur - cycle);
        } else {
            t = std::clamp(t, 0., dur);
        }
        size_t i = 0;
        while (i + 1 < keys.size() && keys[i + 1].time < t)
            ++i;
        if (i + 1 >= keys.size())
            return keys.back().value;
        double span = keys[i + 1].time - keys[i].time;
        double u = span > 1e-9 ? std::clamp((t - keys[i].time) / span, 0., 1.) : 0.;
        if (ease == Ease::SmoothStep)
            u = u * u * (3. - 2. * u);
        else if (ease == Ease::EaseInOut)
            u = u < .5 ? 4 * u * u * u : 1. - std::pow(-2 * u + 2, 3) * .5;
        return keys[i].value + (keys[i + 1].value - keys[i].value) * float(u);
    }
};

/// Lightweight declarative animator behavior for root or child entities.
/// Combine with Entity::setParent() to animate articulated limbs, turrets, doors and props.
class Animator final : public Behavior {
    Vec3 basePosition{}, baseRotation{}, baseScale{1, 1, 1};
    bool capturedBase = false;
    double elapsed = 0;

  public:
    double speed = 1.0;
    bool playing = true;
    // Procedural motion layers (applied around the entity's initial local transform).
    Vec3 spinRate{};            // Radians per second added to local rotation
    Vec3 bobAmplitude{};        // Sinusoidal local position offset
    double bobSpeed = 0;        // Radians per second
    double bobPhase = 0;
    Vec3 swayAmplitude{};       // Sinusoidal local rotation offset (ideal for limbs/pendulums)
    double swaySpeed = 0;       // Radians per second
    double swayPhase = 0;
    // Optional keyframe tracks (override local position/rotation/scale when non-empty).
    KeyframeTrack positionTrack, rotationTrack, scaleTrack;

    Animator &spin(Vec3 radiansPerSec) {
        spinRate = radiansPerSec;
        return *this;
    }
    Animator &bob(Vec3 amplitude, double radiansPerSec, double phase = 0) {
        bobAmplitude = amplitude;
        bobSpeed = radiansPerSec;
        bobPhase = phase;
        return *this;
    }
    Animator &sway(Vec3 rotationAmplitude, double radiansPerSec, double phase = 0) {
        swayAmplitude = rotationAmplitude;
        swaySpeed = radiansPerSec;
        swayPhase = phase;
        return *this;
    }
    void resetBase() {
        auto e = entity();
        auto &tr = e.transform();
        basePosition = tr.position;
        baseRotation = tr.rotation;
        baseScale = tr.scale;
        capturedBase = true;
    }
    void onStart() override {
        if (!capturedBase)
            resetBase();
    }
    void onUpdate(double dt) override {
        if (!capturedBase)
            resetBase();
        if (!playing)
            return;
        elapsed += dt * speed;
        auto e = entity();
        auto &tr = e.transform();
        if (!positionTrack.empty()) {
            tr.position = positionTrack.evaluate(elapsed);
        } else if (bobSpeed != 0) {
            tr.position =
                basePosition + bobAmplitude * float(std::sin(elapsed * bobSpeed + bobPhase));
        }
        if (!rotationTrack.empty()) {
            tr.rotation = rotationTrack.evaluate(elapsed);
        } else {
            Vec3 rot = baseRotation + spinRate * float(elapsed);
            if (swaySpeed != 0)
                rot += swayAmplitude * float(std::sin(elapsed * swaySpeed + swayPhase));
            tr.rotation = rot;
        }
        if (!scaleTrack.empty())
            tr.scale = scaleTrack.evaluate(elapsed);
    }
    double time() const { return elapsed; }
};
} // namespace sos
