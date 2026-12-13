#pragma once
#include "assets/ModelAsset.hpp"
#include "scene/Behavior.hpp"
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
namespace sos {
/// Unity-style animation controller for spawned ModelAssets. Evaluates hierarchical node channels
/// with SLERP cross-fading and updates GPU skinning bone palettes every frame.
class AnimationPlayer final : public Behavior {
    ModelAssetPtr model;
    std::vector<std::uint64_t> nodeEntities;    // Parallel to model->nodes
    std::vector<std::uint64_t> skinnedEntities; // Spawned entities carrying SkinnedMeshComponent
    std::unordered_map<std::string, std::uint64_t> nodesByName;

    struct State {
        int clip = -1;
        double time = 0;
        bool loop = true;
    };
    State current{}, previous{};
    double blendDuration = 0, blendElapsed = 0;
    float playbackSpeed = 1.f;
    bool playing = false;

    void applyPose();
    void updateSkinPalettes();

  public:
    AnimationPlayer(ModelAssetPtr asset, std::vector<std::uint64_t> nodeIds,
                    std::vector<std::uint64_t> skinnedIds);
    /// Starts playing the named clip (or clip index) with optional smooth cross-fade in seconds.
    bool play(std::string_view clipName, bool loop = true, double blendSeconds = .15);
    bool playIndex(int index, bool loop = true, double blendSeconds = .15);
    void pause() { playing = false; }
    void resume() { playing = true; }
    void setSpeed(float s) {
        if (std::isfinite(s))
            playbackSpeed = s;
    }
    float speed() const { return playbackSpeed; }
    bool isPlaying() const { return playing && current.clip >= 0; }
    std::string currentClip() const;
    double currentTime() const { return current.time; }
    std::vector<std::string> clipNames() const;
    /// Finds a spawned child/bone entity by node name (e.g. to parent a weapon or lantern to a hand).
    Entity *findNode(std::string_view nodeName) const;
    Entity *nodeEntity(int nodeIndex) const;
    void onStart() override;
    void onUpdate(double dt) override;
};
} // namespace sos
