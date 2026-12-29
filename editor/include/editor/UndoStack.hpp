#pragma once
#include "audio/AudioTypes.hpp"
#include "render/CameraRig.hpp"
#include "scene/Scene.hpp"
#include "scene/SceneLighting.hpp"
#include "scene/SceneSerializer.hpp"
#include "scene/TransformComponent.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>

namespace sos::editor {

class EditorCommand {
  public:
    virtual ~EditorCommand() = default;
    virtual std::string label() const = 0;
    virtual void execute(Scene &scene) = 0;
    virtual void undo(Scene &scene) = 0;
};

/// 128-deep undo/redo history with exact save-point dirty tracking.
class UndoStack {
    static constexpr std::size_t kMaxDepth = 128;
    std::deque<std::unique_ptr<EditorCommand>> stack_;
    std::size_t cursor_ = 0;
    std::optional<std::size_t> savedCursor_ = 0;

  public:
    void pushAndExecute(std::unique_ptr<EditorCommand> cmd, Scene &scene);
    /// Pushes a command whose forward effect was ALREADY applied live (e.g. gizmo drag or slider scrub).
    void pushAlreadyExecuted(std::unique_ptr<EditorCommand> cmd);

    bool canUndo() const { return cursor_ > 0; }
    bool canRedo() const { return cursor_ < stack_.size(); }
    std::string undoLabel() const { return canUndo() ? stack_[cursor_ - 1]->label() : ""; }
    std::string redoLabel() const { return canRedo() ? stack_[cursor_]->label() : ""; }

    bool undo(Scene &scene);
    bool redo(Scene &scene);

    void clear();
    void markSaved() { savedCursor_ = cursor_; }
    bool isDirty() const { return !savedCursor_.has_value() || *savedCursor_ != cursor_; }
    std::size_t size() const { return stack_.size(); }
    std::size_t cursor() const { return cursor_; }
};

class TransformCommand : public EditorCommand {
    std::uint64_t entityId_;
    TransformComponent before_, after_;

  public:
    TransformCommand(std::uint64_t id, const TransformComponent &before,
                     const TransformComponent &after)
        : entityId_(id), before_(before), after_(after) {}
    std::string label() const override { return "Transform"; }
    void execute(Scene &scene) override;
    void undo(Scene &scene) override;
};

class EntitySnapshotCommand : public EditorCommand {
    std::string label_;
    std::uint64_t entityId_;
    std::string beforeJson_, afterJson_;
    SceneSerializeOptions opt_{};

  public:
    EntitySnapshotCommand(std::string label, std::uint64_t id, std::string beforeJson,
                          std::string afterJson, SceneSerializeOptions opt = {})
        : label_(std::move(label)), entityId_(id), beforeJson_(std::move(beforeJson)),
          afterJson_(std::move(afterJson)), opt_(std::move(opt)) {}
    std::string label() const override { return label_; }
    void execute(Scene &scene) override;
    void undo(Scene &scene) override;
};

class CreateEntityCommand : public EditorCommand {
    std::string label_;
    std::string subtreeJson_;
    std::uint64_t rootId_ = 0;
    std::uint64_t parentId_ = 0;
    SceneSerializeOptions opt_{};

  public:
    CreateEntityCommand(std::string label, std::string subtreeJson, std::uint64_t rootId,
                        std::uint64_t parentId, SceneSerializeOptions opt = {})
        : label_(std::move(label)), subtreeJson_(std::move(subtreeJson)), rootId_(rootId),
          parentId_(parentId), opt_(std::move(opt)) {
        opt_.preserveIds = true;
    }
    std::string label() const override { return label_; }
    std::uint64_t rootId() const { return rootId_; }
    void execute(Scene &scene) override;
    void undo(Scene &scene) override;
};

class DeleteSubtreeCommand : public EditorCommand {
    std::string label_;
    std::string subtreeJson_;
    std::uint64_t rootId_ = 0;
    std::uint64_t parentId_ = 0;
    SceneSerializeOptions opt_{};

  public:
    DeleteSubtreeCommand(std::string label, std::string subtreeJson, std::uint64_t rootId,
                         std::uint64_t parentId, SceneSerializeOptions opt = {})
        : label_(std::move(label)), subtreeJson_(std::move(subtreeJson)), rootId_(rootId),
          parentId_(parentId), opt_(std::move(opt)) {
        opt_.preserveIds = true;
    }
    std::string label() const override { return label_; }
    void execute(Scene &scene) override;
    void undo(Scene &scene) override;
};

class ReparentCommand : public EditorCommand {
    std::uint64_t entityId_ = 0;
    std::uint64_t oldParent_ = 0, newParent_ = 0;
    TransformComponent oldLocal_, newLocal_;

  public:
    ReparentCommand(std::uint64_t id, std::uint64_t oldParent, const TransformComponent &oldLocal,
                    std::uint64_t newParent, const TransformComponent &newLocal)
        : entityId_(id), oldParent_(oldParent), newParent_(newParent), oldLocal_(oldLocal),
          newLocal_(newLocal) {}
    std::string label() const override { return "Reparent"; }
    void execute(Scene &scene) override;
    void undo(Scene &scene) override;
};

class SceneSettingsCommand : public EditorCommand {
    std::string label_;
    SceneLighting beforeLight_, afterLight_;
    CameraRig beforeRig_, afterRig_;
    std::uint64_t beforeTarget_ = 0, afterTarget_ = 0;

  public:
    SceneSettingsCommand(std::string label, const SceneLighting &bl, const CameraRig &br,
                         std::uint64_t bt, const SceneLighting &al, const CameraRig &ar,
                         std::uint64_t at)
        : label_(std::move(label)), beforeLight_(bl), afterLight_(al), beforeRig_(br),
          afterRig_(ar), beforeTarget_(bt), afterTarget_(at) {}
    std::string label() const override { return label_; }
    void execute(Scene &scene) override;
    void undo(Scene &scene) override;
};

struct AudioSettingsSnapshot {
    ReverbPreset reverb = ReverbPreset::None;
    std::array<float, audioBusCount> busVolumes{1.f, 1.f, 1.f, 1.f, 1.f};
    std::array<bool, audioBusCount> busMuted{false, false, false, false, false};

    static AudioSettingsSnapshot capture(const SceneAudio &audio);
    void apply(SceneAudio &audio) const;
    bool operator==(const AudioSettingsSnapshot &o) const {
        return reverb == o.reverb && busVolumes == o.busVolumes && busMuted == o.busMuted;
    }
    bool operator!=(const AudioSettingsSnapshot &o) const { return !(*this == o); }
};

class AudioSettingsCommand : public EditorCommand {
    std::string label_;
    AudioSettingsSnapshot before_, after_;

  public:
    AudioSettingsCommand(std::string label, const AudioSettingsSnapshot &before,
                         const AudioSettingsSnapshot &after)
        : label_(std::move(label)), before_(before), after_(after) {}
    std::string label() const override { return label_; }
    void execute(Scene &scene) override;
    void undo(Scene &scene) override;
};

/// Computes local TransformComponent under `newParentId` that preserves `entity`'s current world transform.
TransformComponent computeReparentedLocalTransform(const Scene &scene, const Entity &entity,
                                                   std::uint64_t newParentId);

} // namespace sos::editor
