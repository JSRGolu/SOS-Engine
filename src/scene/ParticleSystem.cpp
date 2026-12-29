#include "scene/ParticleEmitterComponent.hpp"
#include <algorithm>
#include <cmath>
namespace sos {
namespace {
std::uint64_t nextU64(std::uint64_t &s) {
    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    return s;
}
double rand01(std::uint64_t &s) { return double(nextU64(s) >> 11) * (1.0 / 9007199254740992.0); }
double randRange(std::uint64_t &s, double lo, double hi) { return lo + (hi - lo) * rand01(s); }

Vec3 randomDirectionCone(std::uint64_t &rng, Vec3 axis, double maxAngle) {
    axis = unit(axis, {0, 1, 0});
    if (maxAngle <= 1e-5)
        return axis;
    Vec3 ref = std::abs(axis.y) < 0.9 ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
    Vec3 t = unit(cross(ref, axis));
    Vec3 b = cross(axis, t);
    double cosMax = std::cos(std::min(maxAngle, pi));
    double z = cosMax + (1. - cosMax) * rand01(rng);
    double r = std::sqrt(std::max(0., 1. - z * z));
    double phi = rand01(rng) * (2. * pi);
    return unit(t * float(r * std::cos(phi)) + b * float(r * std::sin(phi)) + axis * float(z));
}
} // namespace

void ParticleEmitterComponent::prewarm(double seconds, Vec3 worldOrigin, Vec3 worldUp) {
    if (seconds <= 0.0)
        return;
    constexpr double kStep = 1.0 / 60.0;
    int steps = std::clamp(int(std::ceil(seconds / kStep)), 1, 600);
    for (int i = 0; i < steps; ++i)
        step(kStep, worldOrigin, worldUp);
}

void ParticleEmitterComponent::step(double dt, Vec3 worldOrigin, Vec3 worldUp) {
    if (dt <= 0.)
        return;
    if (!rngInit) {
        rngState = (seed ? seed : 1ull) ^ 0x9e3779b97f4a7c15ull;
        rngInit = true;
    }

    // 1. Update existing particles (swap-and-pop dead ones for zero allocations).
    const double damp = std::max(0., 1. - double(drag) * dt);
    for (std::size_t i = 0; i < live.size();) {
        Particle &pt = live[i];
        pt.age += float(dt);
        if (pt.age >= pt.lifetime) {
            live[i] = live.back();
            live.pop_back();
            continue;
        }
        const float fdt = float(dt);
        pt.velocity += gravity * fdt;
        pt.velocity = pt.velocity * float(damp);
        pt.position += pt.velocity * fdt;
        pt.rotation += pt.rotationSpeed * float(dt);
        if (bounceFloor && worldSpace && pt.position.y < floorY && pt.velocity.y < 0.) {
            pt.position.y = floorY;
            pt.velocity.y = -pt.velocity.y * double(restitution);
            pt.velocity.x *= 0.78;
            pt.velocity.z *= 0.78;
        }
        ++i;
    }

    // 2. Spawn continuous + burst particles up to maxParticles.
    std::uint32_t toSpawn = pendingBursts;
    pendingBursts = 0;
    if (playing && rate > 0.f) {
        emitCarry += rate * float(dt);
        auto whole = std::uint32_t(emitCarry);
        emitCarry -= float(whole);
        toSpawn += whole;
    }
    if (toSpawn == 0 || live.size() >= maxParticles)
        return;

    const std::size_t budget =
        std::min<std::size_t>(toSpawn, std::size_t(maxParticles) - live.size());
    if (live.capacity() < maxParticles)
        live.reserve(std::min<std::uint32_t>(maxParticles, 512));

    const Vec3 basePos = worldSpace ? (worldOrigin + localOffset) : localOffset;
    const Vec3 emitAxis = length(direction) > 1e-5 ? unit(direction) : unit(worldUp, {0, 1, 0});

    for (std::size_t k = 0; k < budget; ++k) {
        Vec3 spawnOffset{};
        Vec3 dir = randomDirectionCone(rngState, emitAxis, double(spread));
        switch (shape) {
        case EmitterShape::Point:
            break;
        case EmitterShape::Sphere: {
            double u = rand01(rngState) * 2. - 1.;
            double phi = rand01(rngState) * 2. * pi;
            double r = std::cbrt(rand01(rngState)) * shapeExtents.x;
            double s = std::sqrt(std::max(0., 1. - u * u));
            Vec3 radial{s * std::cos(phi), u, s * std::sin(phi)};
            spawnOffset = radial * float(r);
            if (spread >= 3.0f)
                dir = unit(radial, emitAxis);
            break;
        }
        case EmitterShape::Box:
            spawnOffset = {randRange(rngState, -shapeExtents.x, shapeExtents.x),
                           randRange(rngState, -shapeExtents.y, shapeExtents.y),
                           randRange(rngState, -shapeExtents.z, shapeExtents.z)};
            break;
        case EmitterShape::Cone: {
            double phi = rand01(rngState) * 2. * pi;
            double rad = std::sqrt(rand01(rngState)) * shapeExtents.x;
            Vec3 ref = std::abs(emitAxis.y) < 0.9 ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
            Vec3 t = unit(cross(ref, emitAxis));
            Vec3 b = cross(emitAxis, t);
            spawnOffset = (t * float(std::cos(phi)) + b * float(std::sin(phi))) * float(rad);
            dir = randomDirectionCone(rngState, emitAxis,
                                      shapeExtents.y > 0.01 ? shapeExtents.y : double(spread));
            break;
        }
        }

        Particle pt;
        pt.position = basePos + spawnOffset;
        double spd = randRange(rngState, double(speedMin), double(std::max(speedMin, speedMax)));
        pt.velocity = dir * float(spd);
        pt.lifetime = float(
            std::max(0.05, randRange(rngState, double(lifetimeMin),
                                     double(std::max(lifetimeMin, lifetimeMax)))));
        pt.rotation = float(rand01(rngState) * 2. * pi);
        pt.rotationSpeed =
            float(randRange(rngState, double(rotationSpeedMin), double(rotationSpeedMax)));
        pt.sizeScale = float(randRange(rngState, 0.80, 1.25));
        live.push_back(pt);
    }
}

ParticleEmitterComponent ParticleEmitterComponent::fire(float scale) {
    ParticleEmitterComponent e;
    e.shape = EmitterShape::Cone;
    e.sprite = ParticleSprite::SoftGlow;
    e.blend = BlendStyle::Additive;
    e.rate = 55.f;
    e.maxParticles = 180;
    e.shapeExtents = {0.16 * scale, 0.28, 0.16 * scale};
    e.direction = {0, 1, 0};
    e.lifetimeMin = 0.45f;
    e.lifetimeMax = 0.88f;
    e.speedMin = 1.1f * scale;
    e.speedMax = 2.2f * scale;
    e.spread = 0.24f;
    e.gravity = {0, 1.4, 0}; // Buoyant rising flame
    e.drag = 0.6f;
    e.sizeStart = 0.34f * scale;
    e.sizeEnd = 0.06f * scale;
    e.colorStart = {1.0, 0.90, 0.55};
    e.colorEnd = {1.0, 0.18, 0.02};
    e.opacityStart = 0.90f;
    e.opacityEnd = 0.f;
    e.emissionStart = 4.8f;
    e.emissionEnd = 0.6f;
    return e;
}

ParticleEmitterComponent ParticleEmitterComponent::smoke(float scale) {
    ParticleEmitterComponent e;
    e.shape = EmitterShape::Cone;
    e.sprite = ParticleSprite::SmokePuff;
    e.blend = BlendStyle::Alpha;
    e.rate = 18.f;
    e.maxParticles = 120;
    e.shapeExtents = {0.20 * scale, 0.35, 0.20 * scale};
    e.direction = {0, 1, 0};
    e.lifetimeMin = 1.4f;
    e.lifetimeMax = 2.4f;
    e.speedMin = 0.7f * scale;
    e.speedMax = 1.4f * scale;
    e.spread = 0.35f;
    e.gravity = {0.25, 0.55, 0.1}; // Gentle upward drift + breeze
    e.drag = 0.45f;
    e.sizeStart = 0.30f * scale;
    e.sizeEnd = 1.25f * scale;
    e.rotationSpeedMin = -0.7f;
    e.rotationSpeedMax = 0.7f;
    e.colorStart = {0.32, 0.30, 0.28};
    e.colorEnd = {0.58, 0.58, 0.60};
    e.opacityStart = 0.45f;
    e.opacityEnd = 0.f;
    e.emissionStart = 0.15f;
    e.emissionEnd = 0.05f;
    return e;
}

ParticleEmitterComponent ParticleEmitterComponent::sparks(std::uint32_t maxCount) {
    ParticleEmitterComponent e;
    e.shape = EmitterShape::Sphere;
    e.sprite = ParticleSprite::Spark;
    e.blend = BlendStyle::Additive;
    e.stretchWithVelocity = true;
    e.stretchFactor = 0.18f;
    e.rate = 30.f;
    e.maxParticles = maxCount;
    e.shapeExtents = {0.12, 0.12, 0.12};
    e.direction = {0, 1, 0};
    e.lifetimeMin = 0.65f;
    e.lifetimeMax = 1.45f;
    e.speedMin = 3.2f;
    e.speedMax = 7.2f;
    e.spread = 1.35f;
    e.gravity = {0, -11.5, 0};
    e.drag = 0.35f;
    e.sizeStart = 0.11f;
    e.sizeEnd = 0.03f;
    e.colorStart = {1.0, 0.96, 0.75};
    e.colorEnd = {1.0, 0.32, 0.04};
    e.opacityStart = 1.0f;
    e.opacityEnd = 0.f;
    e.emissionStart = 6.5f;
    e.emissionEnd = 1.0f;
    e.bounceFloor = true;
    e.floorY = 0.03;
    e.restitution = 0.55f;
    return e;
}

ParticleEmitterComponent ParticleEmitterComponent::fireflies(float radius) {
    ParticleEmitterComponent e;
    e.shape = EmitterShape::Box;
    e.sprite = ParticleSprite::SoftGlow;
    e.blend = BlendStyle::Additive;
    e.rate = 24.f;
    e.maxParticles = 220;
    e.shapeExtents = {radius, 2.2, radius};
    e.direction = {0, 1, 0};
    e.lifetimeMin = 2.8f;
    e.lifetimeMax = 5.2f;
    e.speedMin = 0.25f;
    e.speedMax = 0.75f;
    e.spread = float(pi);
    e.gravity = {0, 0.08, 0};
    e.drag = 0.2f;
    e.sizeStart = 0.14f;
    e.sizeEnd = 0.06f;
    e.colorStart = {0.82, 1.0, 0.38};
    e.colorEnd = {0.35, 0.95, 0.72};
    e.opacityStart = 0.95f;
    e.opacityEnd = 0.f;
    e.emissionStart = 4.2f;
    e.emissionEnd = 0.8f;
    return e;
}

ParticleEmitterComponent ParticleEmitterComponent::rain(float areaRadius) {
    ParticleEmitterComponent e;
    e.shape = EmitterShape::Box;
    e.sprite = ParticleSprite::Spark;
    e.blend = BlendStyle::Alpha;
    e.stretchWithVelocity = true;
    e.stretchFactor = 0.14f;
    e.rate = 380.f;
    e.maxParticles = 600;
    e.shapeExtents = {areaRadius, 1.5, areaRadius};
    e.direction = {0.06, -1, 0.04};
    e.lifetimeMin = 0.75f;
    e.lifetimeMax = 1.25f;
    e.speedMin = 14.f;
    e.speedMax = 18.f;
    e.spread = 0.03f;
    e.gravity = {0, -4.0, 0};
    e.drag = 0.05f;
    e.sizeStart = 0.045f;
    e.sizeEnd = 0.045f;
    e.colorStart = {0.72, 0.84, 0.96};
    e.colorEnd = {0.65, 0.78, 0.92};
    e.opacityStart = 0.55f;
    e.opacityEnd = 0.10f;
    e.emissionStart = 0.6f;
    e.emissionEnd = 0.3f;
    return e;
}

ParticleEmitterComponent ParticleEmitterComponent::magicAura(Vec3 color) {
    ParticleEmitterComponent e;
    e.shape = EmitterShape::Sphere;
    e.sprite = ParticleSprite::SoftGlow;
    e.blend = BlendStyle::Additive;
    e.worldSpace = false;
    e.rate = 40.f;
    e.maxParticles = 140;
    e.shapeExtents = {0.65, 0.65, 0.65};
    e.direction = {0, 1, 0};
    e.lifetimeMin = 0.8f;
    e.lifetimeMax = 1.6f;
    e.speedMin = 0.4f;
    e.speedMax = 1.1f;
    e.spread = 0.9f;
    e.gravity = {0, 0.6, 0};
    e.drag = 0.5f;
    e.sizeStart = 0.18f;
    e.sizeEnd = 0.02f;
    e.colorStart = color;
    e.colorEnd = color * 0.45f + Vec3{0.2f, 0.1f, 0.4f};
    e.opacityStart = 0.9f;
    e.opacityEnd = 0.f;
    e.emissionStart = 5.0f;
    e.emissionEnd = 0.5f;
    return e;
}
} // namespace sos
