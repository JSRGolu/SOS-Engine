#include "editor/UndoStack.hpp"
#include "scene/SceneSerializer.hpp"
#include <cmath>

namespace sos::editor {

void UndoStack::pushAlreadyExecuted(std::unique_ptr<EditorCommand> cmd) {
    if (!cmd)
        return;
    while (stack_.size() > cursor_)
        stack_.pop_back();
    if (savedCursor_.has_value() && *savedCursor_ > cursor_)
        savedCursor_.reset();

    stack_.push_back(std::move(cmd));
    cursor_ = stack_.size();
    while (stack_.size() > kMaxDepth) {
        stack_.pop_front();
        if (cursor_ > 0)
            --cursor_;
        if (savedCursor_.has_value()) {
            if (*savedCursor_ == 0)
                savedCursor_.reset();
            else
                --(*savedCursor_);
        }
    }
}

void UndoStack::pushAndExecute(std::unique_ptr<EditorCommand> cmd, Scene &scene) {
    if (!cmd)
        return;
    cmd->execute(scene);
    pushAlreadyExecuted(std::move(cmd));
}

bool UndoStack::undo(Scene &scene) {
    if (!canUndo())
        return false;
    --cursor_;
    stack_[cursor_]->undo(scene);
    return true;
}

bool UndoStack::redo(Scene &scene) {
    if (!canRedo())
        return false;
    stack_[cursor_]->execute(scene);
    ++cursor_;
    return true;
}

void UndoStack::clear() {
    stack_.clear();
    cursor_ = 0;
    savedCursor_ = 0;
}

void TransformCommand::execute(Scene &scene) {
    if (Entity *e = scene.find(entityId_)) {
        e->transform = after_;
        e->transform.hasPrevious = false;
    }
}

void TransformCommand::undo(Scene &scene) {
    if (Entity *e = scene.find(entityId_)) {
        e->transform = before_;
        e->transform.hasPrevious = false;
    }
}

void EntitySnapshotCommand::execute(Scene &scene) {
    if (Entity *e = scene.find(entityId_))
        SceneSerializer::applyEntitySnapshot(afterJson_, *e, opt_);
}

void EntitySnapshotCommand::undo(Scene &scene) {
    if (Entity *e = scene.find(entityId_))
        SceneSerializer::applyEntitySnapshot(beforeJson_, *e, opt_);
}

void CreateEntityCommand::execute(Scene &scene) {
    if (scene.find(rootId_) != nullptr)
        return;
    SceneSerializer::deserializeEntitySubtree(subtreeJson_, scene, parentId_, opt_);
}

void CreateEntityCommand::undo(Scene &scene) {
    if (Entity *e = scene.find(rootId_)) {
        e->destroy();
        scene.flushDestroyed();
    }
}

void DeleteSubtreeCommand::execute(Scene &scene) {
    if (Entity *e = scene.find(rootId_)) {
        e->destroy();
        scene.flushDestroyed();
    }
}

void DeleteSubtreeCommand::undo(Scene &scene) {
    if (scene.find(rootId_) != nullptr)
        return;
    SceneSerializer::deserializeEntitySubtree(subtreeJson_, scene, parentId_, opt_);
}

void ReparentCommand::execute(Scene &scene) {
    if (Entity *e = scene.find(entityId_)) {
        if (newParent_ == 0 || scene.find(newParent_)) {
            try {
                e->setParent(newParent_);
                e->transform = newLocal_;
                e->transform.hasPrevious = false;
            } catch (...) {
            }
        }
    }
}

void ReparentCommand::undo(Scene &scene) {
    if (Entity *e = scene.find(entityId_)) {
        if (oldParent_ == 0 || scene.find(oldParent_)) {
            try {
                e->setParent(oldParent_);
                e->transform = oldLocal_;
                e->transform.hasPrevious = false;
            } catch (...) {
            }
        }
    }
}

void SceneSettingsCommand::execute(Scene &scene) {
    scene.lighting = afterLight_;
    scene.rig = afterRig_;
    scene.cameraTarget = afterTarget_;
    scene.invalidateReflectionProbes();
}

void SceneSettingsCommand::undo(Scene &scene) {
    scene.lighting = beforeLight_;
    scene.rig = beforeRig_;
    scene.cameraTarget = beforeTarget_;
    scene.invalidateReflectionProbes();
}

AudioSettingsSnapshot AudioSettingsSnapshot::capture(const SceneAudio &audio) {
    AudioSettingsSnapshot snap;
    snap.reverb = audio.reverb();
    for (std::size_t i = 0; i < audioBusCount; ++i) {
        snap.busVolumes[i] = audio.busVolume(AudioBus(i));
        snap.busMuted[i] = audio.busMuted(AudioBus(i));
    }
    return snap;
}

void AudioSettingsSnapshot::apply(SceneAudio &audio) const {
    audio.setReverb(reverb);
    for (std::size_t i = 0; i < audioBusCount; ++i) {
        audio.setBusVolume(AudioBus(i), busVolumes[i]);
        audio.setBusMuted(AudioBus(i), busMuted[i]);
    }
}

void AudioSettingsCommand::execute(Scene &scene) { after_.apply(scene.audio); }
void AudioSettingsCommand::undo(Scene &scene) { before_.apply(scene.audio); }

TransformComponent computeReparentedLocalTransform(const Scene &scene, const Entity &entity,
                                                   std::uint64_t newParentId) {
    WorldTransform world = scene.worldTransform(entity, false);
    Mat4 localM = world.toMat4();
    if (newParentId != 0) {
        if (const Entity *np = scene.find(newParentId)) {
            Mat4 invParent = scene.worldTransform(*np, false).toMat4().inverseAffine();
            localM = invParent * localM;
        }
    }
    Vec3 col0{localM.m[0], localM.m[1], localM.m[2]};
    Vec3 col1{localM.m[4], localM.m[5], localM.m[6]};
    Vec3 col2{localM.m[8], localM.m[9], localM.m[10]};
    Vec3 pos{localM.m[12], localM.m[13], localM.m[14]};

    double sx = length(col0);
    double sy = length(col1);
    double sz = length(col2);
    if (dot(col0, cross(col1, col2)) < 0.0)
        sz = -sz;

    TransformComponent out;
    out.position = pos;
    out.scale = {sx > 1e-6 ? sx : 1.0, sy > 1e-6 ? sy : 1.0, std::abs(sz) > 1e-6 ? sz : 1.0};
    Vec3 b0 = sx > 1e-6 ? col0 * (1.0 / sx) : Vec3{1, 0, 0};
    Vec3 b1 = sy > 1e-6 ? col1 * (1.0 / sy) : Vec3{0, 1, 0};
    Vec3 b2 = std::abs(sz) > 1e-6 ? col2 * (1.0 / sz) : Vec3{0, 0, 1};
    out.orientation = Quat::fromBasis(b0, b1, b2);
    return out;
}

} // namespace sos::editor
