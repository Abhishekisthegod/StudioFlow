#pragma once

#include "commands/IEditCommand.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace studioflow::commands {

using timeline::AssetEntry;
using timeline::Clip;
using timeline::Marker;
using timeline::RationalTime;
using timeline::Sequence;
using timeline::Track;
using timeline::Transform;
using timeline::Transition;

// Merge IDs for coalescing adjacent commands during continuous gestures.
namespace MergeIds {
inline constexpr int kNone = -1;
inline constexpr int kClipGain = 1001;
inline constexpr int kClipTransform = 1002;
inline constexpr int kTrackVolume = 1003;
}  // namespace MergeIds

class ImportAssetCommand final : public IEditCommand {
public:
    explicit ImportAssetCommand(AssetEntry asset);

    Result<void> execute(Project &project) override;
    Result<void> undo(Project &project) override;
    std::string label() const override { return "Import Asset"; }

private:
    AssetEntry m_asset;
};

class AddSequenceCommand final : public IEditCommand {
public:
    explicit AddSequenceCommand(Sequence sequence);

    Result<void> execute(Project &project) override;
    Result<void> undo(Project &project) override;
    std::string label() const override { return "Add Sequence"; }
    std::optional<EntityId> affectedSequenceId() const override { return m_sequence.id; }

private:
    Sequence m_sequence;
};

class AddTrackCommand final : public IEditCommand {
public:
    AddTrackCommand(EntityId sequenceId, Track track, std::optional<size_t> insertIndex = std::nullopt);

    Result<void> execute(Project &project) override;
    Result<void> undo(Project &project) override;
    std::string label() const override { return "Add Track"; }
    std::optional<EntityId> affectedSequenceId() const override { return m_sequenceId; }
    std::vector<EntityId> affectedTrackIds() const override { return {m_track.id}; }

private:
    EntityId m_sequenceId;
    Track m_track;
    std::optional<size_t> m_insertIndex;
    size_t m_actualIndex = 0;
};

class InsertClipCommand final : public IEditCommand {
public:
    InsertClipCommand(EntityId sequenceId, EntityId trackId, Clip clip);

    Result<void> execute(Project &project) override;
    Result<void> undo(Project &project) override;
    std::string label() const override { return "Insert Clip"; }
    std::optional<EntityId> affectedSequenceId() const override { return m_sequenceId; }
    std::vector<EntityId> affectedTrackIds() const override { return {m_trackId}; }
    std::optional<TimeRange> affectedRange() const override { return m_clip.timelineRange(); }

private:
    EntityId m_sequenceId;
    EntityId m_trackId;
    Clip m_clip;
};

class MoveClipCommand final : public IEditCommand {
public:
    MoveClipCommand(
        EntityId sequenceId,
        EntityId clipId,
        RationalTime newTimelineStart,
        std::optional<EntityId> newTrackId = std::nullopt
    );

    Result<void> execute(Project &project) override;
    Result<void> undo(Project &project) override;
    std::string label() const override { return "Move Clip"; }
    std::optional<EntityId> affectedSequenceId() const override { return m_sequenceId; }
    std::vector<EntityId> affectedTrackIds() const override;
    std::optional<TimeRange> affectedRange() const override;

private:
    EntityId m_sequenceId;
    EntityId m_clipId;
    RationalTime m_newStart;
    std::optional<EntityId> m_newTrackId;

    bool m_captured = false;
    EntityId m_oldTrackId;
    RationalTime m_oldStart;
    std::optional<RationalTime> m_duration;
};

enum class TrimEdge {
    In,
    Out,
};

class TrimClipCommand final : public IEditCommand {
public:
    // delta is in timeline time:
    // - TrimEdge::In: positive delta shortens head (moves timelineStart right & advances sourceRange.start).
    // - TrimEdge::Out: positive delta extends tail (increases sourceRange.duration).
    TrimClipCommand(EntityId sequenceId, EntityId clipId, TrimEdge edge, RationalTime timelineDelta);

    Result<void> execute(Project &project) override;
    Result<void> undo(Project &project) override;
    std::string label() const override;
    std::optional<EntityId> affectedSequenceId() const override { return m_sequenceId; }
    std::vector<EntityId> affectedTrackIds() const override;
    std::optional<TimeRange> affectedRange() const override;

private:
    EntityId m_sequenceId;
    EntityId m_clipId;
    TrimEdge m_edge;
    RationalTime m_delta;

    bool m_captured = false;
    EntityId m_trackId;
    Clip m_before;
    Clip m_after;
};

class SplitClipCommand final : public IEditCommand {
public:
    // newRightClipId is fixed inside the command so undo/redo always restores identical UUIDs.
    SplitClipCommand(
        EntityId sequenceId,
        EntityId clipId,
        RationalTime splitTime,
        EntityId newRightClipId = {}
    );

    const EntityId &rightClipId() const noexcept { return m_rightClipId; }

    Result<void> execute(Project &project) override;
    Result<void> undo(Project &project) override;
    std::string label() const override { return "Split Clip"; }
    std::optional<EntityId> affectedSequenceId() const override { return m_sequenceId; }
    std::vector<EntityId> affectedTrackIds() const override;
    std::optional<TimeRange> affectedRange() const override;

private:
    EntityId m_sequenceId;
    EntityId m_clipId;
    RationalTime m_splitTime;
    EntityId m_rightClipId;

    bool m_captured = false;
    EntityId m_trackId;
    Clip m_before;
    Clip m_left;
    Clip m_right;
};

enum class DeleteMode {
    Lift,    // Remove clip(s) and leave gap.
    Ripple,  // Remove clip(s) and shift subsequent clips on the same track left.
};

class DeleteClipCommand final : public IEditCommand {
public:
    DeleteClipCommand(EntityId sequenceId, EntityId clipId, DeleteMode mode = DeleteMode::Lift);

    Result<void> execute(Project &project) override;
    Result<void> undo(Project &project) override;
    std::string label() const override;
    std::optional<EntityId> affectedSequenceId() const override { return m_sequenceId; }
    std::vector<EntityId> affectedTrackIds() const override;

private:
    EntityId m_sequenceId;
    EntityId m_clipId;
    DeleteMode m_mode;

    bool m_captured = false;
    EntityId m_trackId;
    std::vector<Clip> m_beforeClips;
    std::vector<Transition> m_beforeTransitions;
    std::vector<Clip> m_afterClips;
    std::vector<Transition> m_afterTransitions;
};

class SetClipAudioGainCommand final : public IEditCommand {
public:
    SetClipAudioGainCommand(EntityId sequenceId, EntityId clipId, double newGainDb);

    Result<void> execute(Project &project) override;
    Result<void> undo(Project &project) override;
    std::string label() const override { return "Change Clip Audio Gain"; }
    int mergeId() const override { return MergeIds::kClipGain; }
    bool tryMergeWith(const IEditCommand &next) override;
    std::optional<EntityId> affectedSequenceId() const override { return m_sequenceId; }
    std::vector<EntityId> affectedTrackIds() const override;

private:
    EntityId m_sequenceId;
    EntityId m_clipId;
    double m_newGainDb = 0.0;
    bool m_captured = false;
    EntityId m_trackId;
    double m_oldGainDb = 0.0;
};

class SetClipTransformCommand final : public IEditCommand {
public:
    SetClipTransformCommand(EntityId sequenceId, EntityId clipId, Transform newTransform);

    Result<void> execute(Project &project) override;
    Result<void> undo(Project &project) override;
    std::string label() const override { return "Update Clip Transform"; }
    int mergeId() const override { return MergeIds::kClipTransform; }
    bool tryMergeWith(const IEditCommand &next) override;
    std::optional<EntityId> affectedSequenceId() const override { return m_sequenceId; }
    std::vector<EntityId> affectedTrackIds() const override;

private:
    EntityId m_sequenceId;
    EntityId m_clipId;
    Transform m_newTransform;
    bool m_captured = false;
    EntityId m_trackId;
    Transform m_oldTransform;
};

class AddTransitionCommand final : public IEditCommand {
public:
    AddTransitionCommand(EntityId sequenceId, EntityId trackId, Transition transition);

    Result<void> execute(Project &project) override;
    Result<void> undo(Project &project) override;
    std::string label() const override { return "Add Transition"; }
    std::optional<EntityId> affectedSequenceId() const override { return m_sequenceId; }
    std::vector<EntityId> affectedTrackIds() const override { return {m_trackId}; }

private:
    EntityId m_sequenceId;
    EntityId m_trackId;
    Transition m_transition;
};

class AddSequenceMarkerCommand final : public IEditCommand {
public:
    AddSequenceMarkerCommand(EntityId sequenceId, Marker marker);

    Result<void> execute(Project &project) override;
    Result<void> undo(Project &project) override;
    std::string label() const override { return "Add Marker"; }
    std::optional<EntityId> affectedSequenceId() const override { return m_sequenceId; }

private:
    EntityId m_sequenceId;
    Marker m_marker;
};

}  // namespace studioflow::commands
