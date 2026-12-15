#pragma once
#include "core/Math.hpp"
#include "render/MaterialAsset.hpp"
#include <cstdint>
#include <vector>
namespace sos {
enum class EmitterShape : std::uint8_t { Point, Sphere, Box, Cone };
enum class ParticleSprite : std::uint8_t { SoftGlow, SmokePuff, Spark, Ring };

/// One live simulated particle inside a ParticleEmitterComponent.
struct Particle {
    Vec3 position{};
    Vec3 velocity{};
    float age = 0.f;
    float lifetime = 1.f;
    float rotation = 0.f;
    float rotationSpeed = 0.f;
    float sizeScale = 1.f;
};

/// Deterministic CPU-simulated, GPU-instanced HDR particle emitter attachable to any Entity
/// (automatically follows parent hierarchies and animated glTF bones).
struct ParticleEmitterComponent {
    EmitterShape shape = EmitterShape::Point;
    ParticleSprite sprite = ParticleSprite::SoftGlow;
    TextureImagePtr customSprite; // Optional custom RGBA sprite overriding built-in `sprite`
    BlendStyle blend = BlendStyle::Additive;

    bool playing = true;
    bool worldSpace = true;
    bool stretchWithVelocity = false; // Elongate billboard along velocity (rain, sparks)
    float stretchFactor = 0.14f;

    float rate = 35.f;           // Continuous particles emitted per second
    std::uint32_t maxParticles = 256;
    Vec3 shapeExtents{.15, .15, .15}; // Sphere radius = .x, Cone radius = .x & angle = .y (rad)
    Vec3 localOffset{};
    Vec3 direction{0, 1, 0};

    float lifetimeMin = 0.6f, lifetimeMax = 1.2f;
    float speedMin = 1.2f, speedMax = 2.6f;
    float spread = 0.35f;        // Random angular spread around direction (radians)
    Vec3 gravity{0, -2.5, 0};
    float drag = 0.25f;

    float sizeStart = 0.22f, sizeEnd = 0.04f;
    float rotationSpeedMin = -1.5f, rotationSpeedMax = 1.5f;

    Vec3 colorStart{1.0, 0.85, 0.45};
    Vec3 colorEnd{0.95, 0.22, 0.04};
    float opacityStart = 0.95f, opacityEnd = 0.f;
    float emissionStart = 4.5f, emissionEnd = 0.5f; // Linear HDR multiplier (drives bloom!)

    bool bounceFloor = false;
    double floorY = 0.0;
    float restitution = 0.48f;

    std::uint64_t seed = 1;

    // Runtime state updated deterministically inside Scene::tick()
    std::vector<Particle> live;
    std::uint32_t pendingBursts = 0;
    float emitCarry = 0.f;
    std::uint64_t rngState = 0;
    bool rngInit = false;

    void emitBurst(std::uint32_t count) { pendingBursts += count; }
    void clear() {
        live.clear();
        emitCarry = 0.f;
        pendingBursts = 0;
        rngInit = false;
    }
    void restart() { clear(); }
    void setSeed(std::uint64_t newSeed) {
        seed = newSeed ? newSeed : 1ull;
        rngInit = false;
    }
    /// Simulates `seconds` in fixed 1/60s steps so looping effects (fire, rain, aura) start full.
    void prewarm(double seconds, Vec3 worldOrigin, Vec3 worldUp = {0, 1, 0});

    /// Advances simulation by `dt` seconds at the emitter's current world origin & orientation.
    void step(double dt, Vec3 worldOrigin, Vec3 worldUp = {0, 1, 0});

    // --- One-line VFX presets ---
    static ParticleEmitterComponent fire(float scale = 1.f);
    static ParticleEmitterComponent smoke(float scale = 1.f);
    static ParticleEmitterComponent sparks(std::uint32_t maxCount = 240);
    static ParticleEmitterComponent fireflies(float radius = 8.f);
    static ParticleEmitterComponent rain(float areaRadius = 14.f);
    static ParticleEmitterComponent magicAura(Vec3 color = {.30, .82, 1.0});
};
} // namespace sos
