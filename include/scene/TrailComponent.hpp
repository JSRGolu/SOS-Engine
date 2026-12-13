#pragma once
#include "core/Math.hpp"
#include "render/MaterialAsset.hpp"
#include <cstdint>
#include <deque>
namespace sos {
/// Camera-facing glowing 3D ribbon trail attached to any moving Entity (projectiles, comets,
/// animated glTF weapon/hand bones). Updated automatically inside Scene::tick().
struct TrailComponent {
    struct Point {
        Vec3 position{};
        float age = 0.f;
    };
    bool emitting = true;
    float lifetime = 0.60f;
    float minVertexDistance = 0.08f;
    std::uint32_t maxPoints = 48;

    float widthStart = 0.24f;
    float widthEnd = 0.02f;
    Vec3 colorStart{0.35, 0.92, 1.0};
    Vec3 colorEnd{0.10, 0.28, 0.95};
    float opacityStart = 0.95f;
    float opacityEnd = 0.0f;
    float emission = 4.2f;
    BlendStyle blend = BlendStyle::Additive;

    std::deque<Point> points;

    void clear() { points.clear(); }

    void step(double dt, Vec3 worldPos) {
        if (dt <= 0.)
            return;
        for (auto &pt : points)
            pt.age += float(dt);
        while (!points.empty() && points.back().age >= lifetime)
            points.pop_back();
        if (!emitting)
            return;
        if (points.empty()) {
            points.push_front({worldPos, 0.f});
        } else {
            double moved = length(worldPos - points.front().position);
            if (moved >= double(minVertexDistance)) {
                points.push_front({worldPos, 0.f});
                while (points.size() > maxPoints)
                    points.pop_back();
            } else {
                // Keep head glued smoothly to live entity position with zero lag!
                points.front().position = worldPos;
                points.front().age = 0.f;
            }
        }
    }
};
} // namespace sos
