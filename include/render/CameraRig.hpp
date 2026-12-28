#pragma once
#include "physics/Ray.hpp"
#include "render/Camera.hpp"
#include "render/FrameSize.hpp"
#include "render/Projection.hpp"
#include <cstdint>

namespace sos {
class Scene;
class Entity;

enum class CameraMode { FirstPerson, ThirdPerson, TopDown };

class CameraRig {
    bool initialized = false;
    double activeDistance = -1.0;

  public:
    Camera camera;
    /// Used by the renderer and by picking, so both always agree.
    Projection projection;
    CameraMode mode = CameraMode::FirstPerson;
    Vec3 followOffset{0, 4, 7}, overheadOffset{0, 17, 10};
    double eyeHeight = .67;

    // Third-person orbit mode controls (opt-in via orbitEnabled = true).
    bool orbitEnabled = false;
    double orbitYaw = 0.0;
    double orbitPitch = 0.35;
    double orbitDistance = 7.0;
    double orbitMinPitch = -1.2;
    double orbitMaxPitch = 1.2;
    double orbitMinDistance = 1.5;
    double orbitMaxDistance = 25.0;
    double followSmoothness = 10.0;
    Vec3 orbitTargetOffset{0, 1.0, 0};

    // Milestone 5: opt-in third-person sphereCast wall collision avoidance.
    bool avoidCollisions = false;
    double collisionRadius = 0.30;
    double minFollowDistance = 1.1;
    double pullInSpeed = 22.0;
    double recoverSpeed = 6.0;
    std::uint32_t collisionMask = (1u << 0) | (1u << 1) | (1u << 6); // Default | World | CameraBlock
    Vec3 pivotOffset{0, 1.0, 0};

    void orbit(double dYaw, double dPitch, double dZoom = 0.0);
    void follow(Vec3 position, double dt);
    void follow(Vec3 position, double dt, const Scene *scene, const Entity *ignore = nullptr);
    void resetFollowState() {
        initialized = false;
        activeDistance = -1.0;
    }
    /// x and y are window coordinates from the top left; width and height are the window size.
    Ray screenToWorldRay(double x, double y, unsigned width, unsigned height) const;
    /// Window coordinates, with the aspect ratio taken from the frame's drawable size.
    Ray screenToWorldRay(double x, double y, const FrameSize &) const;

    struct ScreenPoint {
        float x = 0.f, y = 0.f;
        float depth = 0.f;
        bool inFront = false; // true when in front of camera (x, y populated for off-screen clamping)
        bool visible = false; // true when inFront AND inside [0, width] x [0, height]
    };
    /// Projects a world point into top-left window coordinates matching screenToWorldRay/Renderer.
    ScreenPoint worldToScreen(Vec3 worldPos, unsigned width, unsigned height) const;
    ScreenPoint worldToScreen(Vec3 worldPos, const FrameSize &frame) const;
};
} // namespace sos
