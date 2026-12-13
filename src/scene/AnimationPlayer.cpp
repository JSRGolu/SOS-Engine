#include "scene/AnimationPlayer.hpp"
#include "scene/Entity.hpp"
#include "scene/Scene.hpp"
#include <algorithm>
#include <cmath>
namespace sos {
namespace {
Vec3 sampleVec3(const std::vector<AnimKey<Vec3>> &keys, double t, InterpMode mode, Vec3 fallback) {
    if (keys.empty())
        return fallback;
    if (!std::isfinite(t) || keys.size() == 1 || t <= keys.front().time)
        return keys.front().value;
    if (t >= keys.back().time)
        return keys.back().value;
    auto it = std::upper_bound(keys.begin(), keys.end(), t,
                               [](double v, const AnimKey<Vec3> &k) { return v < k.time; });
    if (it == keys.begin())
        return keys.front().value;
    if (it == keys.end())
        return keys.back().value;
    size_t hi = size_t(it - keys.begin());
    size_t lo = hi - 1;
    if (mode == InterpMode::Step)
        return keys[lo].value;
    double span = keys[hi].time - keys[lo].time;
    double u = span > 1e-9 ? std::clamp((t - keys[lo].time) / span, 0., 1.) : 0.;
    return keys[lo].value + (keys[hi].value - keys[lo].value) * u;
}
Quat sampleQuat(const std::vector<AnimKey<Quat>> &keys, double t, InterpMode mode, Quat fallback) {
    if (keys.empty())
        return fallback;
    if (!std::isfinite(t) || keys.size() == 1 || t <= keys.front().time)
        return Quat::normalize(keys.front().value);
    if (t >= keys.back().time)
        return Quat::normalize(keys.back().value);
    auto it = std::upper_bound(keys.begin(), keys.end(), t,
                               [](double v, const AnimKey<Quat> &k) { return v < k.time; });
    if (it == keys.begin())
        return Quat::normalize(keys.front().value);
    if (it == keys.end())
        return Quat::normalize(keys.back().value);
    size_t hi = size_t(it - keys.begin());
    size_t lo = hi - 1;
    if (mode == InterpMode::Step)
        return Quat::normalize(keys[lo].value);
    double span = keys[hi].time - keys[lo].time;
    double u = span > 1e-9 ? std::clamp((t - keys[lo].time) / span, 0., 1.) : 0.;
    return Quat::slerp(keys[lo].value, keys[hi].value, u);
}
void advanceTime(double &time, double dt, double duration, bool loop) {
    if (!std::isfinite(duration) || duration <= 1e-9) {
        time = 0;
        return;
    }
    if (!std::isfinite(time))
        time = 0;
    if (!std::isfinite(dt))
        return;
    time += dt;
    if (!std::isfinite(time)) {
        time = 0;
        return;
    }
    if (loop) {
        time = std::fmod(time, duration);
        if (time < 0)
            time += duration;
    } else {
        time = std::clamp(time, 0., duration);
    }
}
} // namespace

AnimationPlayer::AnimationPlayer(ModelAssetPtr asset, std::vector<std::uint64_t> nodeIds,
                                 std::vector<std::uint64_t> skinnedIds)
    : model(std::move(asset)), nodeEntities(std::move(nodeIds)),
      skinnedEntities(std::move(skinnedIds)) {
    if (model) {
        for (size_t i = 0; i < model->nodes.size() && i < nodeEntities.size(); ++i)
            if (!model->nodes[i].name.empty())
                nodesByName.emplace(model->nodes[i].name, nodeEntities[i]);
    }
}
bool AnimationPlayer::play(std::string_view clipName, bool loop, double blendSeconds) {
    if (!model)
        return false;
    for (size_t i = 0; i < model->clips.size(); ++i)
        if (model->clips[i].name == clipName)
            return playIndex(int(i), loop, blendSeconds);
    return false;
}
bool AnimationPlayer::playIndex(int index, bool loop, double blendSeconds) {
    if (!model || index < 0 || size_t(index) >= model->clips.size())
        return false;
    if (current.clip >= 0 && std::isfinite(blendSeconds) && blendSeconds > 1e-4 &&
        current.clip != index) {
        previous = current;
        blendDuration = blendSeconds;
        blendElapsed = 0;
    } else {
        previous.clip = -1;
        blendDuration = blendElapsed = 0;
    }
    current = {index, 0., loop};
    playing = true;
    if (hasOwner()) {
        applyPose();
        updateSkinPalettes();
    }
    return true;
}
std::string AnimationPlayer::currentClip() const {
    if (!model || current.clip < 0 || size_t(current.clip) >= model->clips.size())
        return {};
    return model->clips[size_t(current.clip)].name;
}
std::vector<std::string> AnimationPlayer::clipNames() const {
    std::vector<std::string> out;
    if (!model)
        return out;
    out.reserve(model->clips.size());
    for (const auto &c : model->clips)
        out.push_back(c.name);
    return out;
}
Entity *AnimationPlayer::findNode(std::string_view nodeName) const {
    auto it = nodesByName.find(std::string(nodeName));
    if (it == nodesByName.end() || !hasOwner())
        return nullptr;
    return scene().find(it->second);
}
Entity *AnimationPlayer::nodeEntity(int nodeIndex) const {
    if (!hasOwner() || nodeIndex < 0 || size_t(nodeIndex) >= nodeEntities.size())
        return nullptr;
    return scene().find(nodeEntities[size_t(nodeIndex)]);
}
void AnimationPlayer::onStart() {
    if (model && current.clip < 0 && !model->clips.empty())
        playIndex(0, true, 0.);
    else
        updateSkinPalettes();
}
void AnimationPlayer::onUpdate(double dt) {
    if (!model)
        return;
    if (playing && current.clip >= 0 && size_t(current.clip) < model->clips.size()) {
        double scaledDt = dt * double(playbackSpeed);
        advanceTime(current.time, scaledDt, model->clips[size_t(current.clip)].duration,
                    current.loop);
        if (previous.clip >= 0 && size_t(previous.clip) < model->clips.size()) {
            advanceTime(previous.time, scaledDt, model->clips[size_t(previous.clip)].duration,
                        previous.loop);
            blendElapsed += dt;
            if (blendElapsed >= blendDuration)
                previous.clip = -1;
        }
        applyPose();
    }
    updateSkinPalettes();
}
void AnimationPlayer::applyPose() {
    if (!model || !hasOwner() || current.clip < 0)
        return;
    struct Pose {
        Vec3 pos, scale;
        Quat rot;
        bool touched = false;
    };
    const size_t nCount = std::min(model->nodes.size(), nodeEntities.size());
    std::vector<Pose> curPose(nCount), prevPose(nCount);
    for (size_t i = 0; i < nCount; ++i) {
        const auto &n = model->nodes[i];
        curPose[i] = {n.position, n.scale, n.rotation, false};
        prevPose[i] = curPose[i];
    }
    auto evalClip = [&](const State &st, std::vector<Pose> &out) {
        if (st.clip < 0 || size_t(st.clip) >= model->clips.size())
            return;
        for (const auto &ch : model->clips[size_t(st.clip)].channels) {
            if (ch.nodeIndex < 0 || size_t(ch.nodeIndex) >= out.size())
                continue;
            auto &p = out[size_t(ch.nodeIndex)];
            if (!ch.positions.empty())
                p.pos = sampleVec3(ch.positions, st.time, ch.posInterp, p.pos);
            if (!ch.rotations.empty())
                p.rot = sampleQuat(ch.rotations, st.time, ch.rotInterp, p.rot);
            if (!ch.scales.empty())
                p.scale = sampleVec3(ch.scales, st.time, ch.scaleInterp, p.scale);
            p.touched = true;
        }
    };
    evalClip(current, curPose);
    bool blending = previous.clip >= 0 && blendDuration > 1e-4;
    double w = blending ? std::clamp(blendElapsed / blendDuration, 0., 1.) : 1.;
    if (blending)
        evalClip(previous, prevPose);

    auto &s = scene();
    for (size_t i = 0; i < nCount; ++i) {
        if (!curPose[i].touched && (!blending || !prevPose[i].touched))
            continue;
        auto *e = s.find(nodeEntities[i]);
        if (!e)
            continue;
        if (blending) {
            e->transform.position = prevPose[i].pos + (curPose[i].pos - prevPose[i].pos) * w;
            e->transform.orientation = Quat::slerp(prevPose[i].rot, curPose[i].rot, w);
            e->transform.scale = prevPose[i].scale + (curPose[i].scale - prevPose[i].scale) * w;
        } else {
            e->transform.position = curPose[i].pos;
            e->transform.orientation = curPose[i].rot;
            e->transform.scale = curPose[i].scale;
        }
    }
}
void AnimationPlayer::updateSkinPalettes() {
    if (!hasOwner() || skinnedEntities.empty())
        return;
    auto &s = scene();
    for (auto sid : skinnedEntities) {
        auto *se = s.find(sid);
        if (!se || !se->skinnedMesh || !se->skinnedMesh->skeleton)
            continue;
        auto &skin = *se->skinnedMesh;
        const auto &bones = skin.skeleton->bones;
        const size_t count = std::min(bones.size(), Skeleton::maxBones);
        skin.palette.resize(count, Mat4::identity());
        Mat4 invMesh = s.worldTransform(*se, s.interpolateTransforms).toMat4().inverseAffine();
        for (size_t b = 0; b < count; ++b) {
            if (b < skin.boneEntities.size()) {
                if (auto *be = s.find(skin.boneEntities[b])) {
                    Mat4 boneWorld = s.worldTransform(*be, s.interpolateTransforms).toMat4();
                    skin.palette[b] = invMesh * boneWorld * bones[b].inverseBind;
                    continue;
                }
            }
            skin.palette[b] = Mat4::identity();
        }
    }
}
} // namespace sos
