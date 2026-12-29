#include "commands/TimelineCommands.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace studioflow::commands {

namespace {

using timeline::ErrorCode;

std::optional<TimeRange> mergeOptionalRanges(
    const std::optional<TimeRange> &a,
    const std::optional<TimeRange> &b
) {
    if (!a.has_value()) {
        return b;
    }
    if (!b.has_value()) {
        return a;
    }
    const auto aEnd = a->end();
    const auto bEnd = b->end();
    if (!aEnd.has_value() || !bEnd.has_value()) {
        return std::nullopt;
    }
    const auto start = (a->start < b->start) ? a->start : b->start;
    const auto end = (*aEnd > *bEnd) ? *aEnd : *bEnd;
    const auto dur = time::RationalTime::sub(end, start);
    if (!dur.has_value()) {
        return std::nullopt;
    }
    return TimeRange{start, *dur};
}

}  // namespace

ImportAssetCommand::ImportAssetCommand(AssetEntry asset)
    : m_asset(std::move(asset)) {
    if (m_asset.id.empty()) {
        m_asset.id = timeline::generateId();
    }
}

Result<void> ImportAssetCommand::execute(Project &project) {
    if (project.findAsset(m_asset.id) != nullptr) {
        return Result<void>::failure(ErrorCode::AlreadyExists, "Asset already exists.");
    }
    project.assets.push_back(m_asset);
    return Result<void>::success();
}

Result<void> ImportAssetCommand::undo(Project &project) {
    auto it = std::find_if(project.assets.begin(), project.assets.end(), [this](const AssetEntry &a) {
        return a.id == m_asset.id;
    });
    if (it == project.assets.end()) {
        return Result<void>::failure(ErrorCode::NotFound, "Asset not found during undo.");
    }
    project.assets.erase(it);
    return Result<void>::success();
}

AddSequenceCommand::AddSequenceCommand(Sequence sequence)
    : m_sequence(std::move(sequence)) {
    if (m_sequence.id.empty()) {
        m_sequence.id = timeline::generateId();
    }
}

Result<void> AddSequenceCommand::execute(Project &project) {
    if (project.findSequence(m_sequence.id) != nullptr) {
        return Result<void>::failure(ErrorCode::AlreadyExists, "Sequence already exists.");
    }
    project.sequences.push_back(m_sequence);
    return Result<void>::success();
}

Result<void> AddSequenceCommand::undo(Project &project) {
    auto it = std::find_if(
        project.sequences.begin(),
        project.sequences.end(),
        [this](const Sequence &s) { return s.id == m_sequence.id; }
    );
    if (it == project.sequences.end()) {
        return Result<void>::failure(ErrorCode::NotFound, "Sequence not found during undo.");
    }
    project.sequences.erase(it);
    return Result<void>::success();
}

AddTrackCommand::AddTrackCommand(
    EntityId sequenceId,
    Track track,
    std::optional<size_t> insertIndex
)
    : m_sequenceId(std::move(sequenceId))
    , m_track(std::move(track))
    , m_insertIndex(insertIndex) {
    if (m_track.id.empty()) {
        m_track.id = timeline::generateId();
    }
}

Result<void> AddTrackCommand::execute(Project &project) {
    Sequence *seq = project.findSequence(m_sequenceId);
    if (seq == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Sequence not found.");
    }
    if (seq->findTrack(m_track.id) != nullptr) {
        return Result<void>::failure(ErrorCode::AlreadyExists, "Track already exists.");
    }
    const size_t idx = m_insertIndex.has_value()
        ? std::min(*m_insertIndex, seq->tracks.size())
        : seq->tracks.size();
    m_actualIndex = idx;
    seq->tracks.insert(seq->tracks.begin() + static_cast<ptrdiff_t>(idx), m_track);
    return Result<void>::success();
}

Result<void> AddTrackCommand::undo(Project &project) {
    Sequence *seq = project.findSequence(m_sequenceId);
    if (seq == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Sequence not found during undo.");
    }
    auto it = std::find_if(seq->tracks.begin(), seq->tracks.end(), [this](const Track &t) {
        return t.id == m_track.id;
    });
    if (it == seq->tracks.end()) {
        return Result<void>::failure(ErrorCode::NotFound, "Track not found during undo.");
    }
    seq->tracks.erase(it);
    return Result<void>::success();
}

InsertClipCommand::InsertClipCommand(EntityId sequenceId, EntityId trackId, Clip clip)
    : m_sequenceId(std::move(sequenceId))
    , m_trackId(std::move(trackId))
    , m_clip(std::move(clip)) {
    if (m_clip.id.empty()) {
        m_clip.id = timeline::generateId();
    }
}

Result<void> InsertClipCommand::execute(Project &project) {
    Sequence *seq = project.findSequence(m_sequenceId);
    if (seq == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Sequence not found.");
    }
    Track *track = seq->findTrack(m_trackId);
    if (track == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Track not found.");
    }
    if (seq->findClip(m_clip.id).clip != nullptr) {
        return Result<void>::failure(ErrorCode::AlreadyExists, "Clip id already exists in sequence.");
    }
    const auto newRange = m_clip.timelineRange();
    if (!newRange.has_value() || !newRange->duration.isPositive()) {
        return Result<void>::failure(ErrorCode::InvalidTime, "Clip must have a positive timeline duration.");
    }
    for (const auto &existing : track->clips) {
        const auto existingRange = existing.timelineRange();
        if (existingRange.has_value() && newRange->overlaps(*existingRange)) {
            return Result<void>::failure(ErrorCode::Overlap, "Clip overlaps an existing clip on the track.");
        }
    }
    track->clips.push_back(m_clip);
    track->sortClips();
    return Result<void>::success();
}

Result<void> InsertClipCommand::undo(Project &project) {
    Sequence *seq = project.findSequence(m_sequenceId);
    if (seq == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Sequence not found during undo.");
    }
    Track *track = seq->findTrack(m_trackId);
    if (track == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Track not found during undo.");
    }
    auto it = std::find_if(track->clips.begin(), track->clips.end(), [this](const Clip &c) {
        return c.id == m_clip.id;
    });
    if (it == track->clips.end()) {
        return Result<void>::failure(ErrorCode::NotFound, "Clip not found during undo.");
    }
    track->clips.erase(it);
    return Result<void>::success();
}

MoveClipCommand::MoveClipCommand(
    EntityId sequenceId,
    EntityId clipId,
    RationalTime newTimelineStart,
    std::optional<EntityId> newTrackId
)
    : m_sequenceId(std::move(sequenceId))
    , m_clipId(std::move(clipId))
    , m_newStart(newTimelineStart)
    , m_newTrackId(std::move(newTrackId)) {
}

Result<void> MoveClipCommand::execute(Project &project) {
    if (!m_newStart.isValid() || m_newStart.isNegative()) {
        return Result<void>::failure(ErrorCode::InvalidTime, "Target timeline start must be non-negative.");
    }
    Sequence *seq = project.findSequence(m_sequenceId);
    if (seq == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Sequence not found.");
    }
    auto loc = seq->findClip(m_clipId);
    if (loc.clip == nullptr || loc.track == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Clip not found.");
    }

    const EntityId targetTrackId = m_newTrackId.value_or(loc.track->id);
    Track *targetTrack = seq->findTrack(targetTrackId);
    if (targetTrack == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Target track not found.");
    }
    if (targetTrack->kind != loc.track->kind) {
        return Result<void>::failure(
            ErrorCode::InvalidArgument,
            "Cannot move clip across incompatible track kinds."
        );
    }

    const auto dur = loc.clip->timelineDuration();
    if (!dur.has_value() || !dur->isPositive()) {
        return Result<void>::failure(ErrorCode::InvalidTime, "Clip duration is invalid.");
    }
    const TimeRange candidateRange{m_newStart, *dur};
    for (const auto &other : targetTrack->clips) {
        if (other.id == m_clipId) {
            continue;
        }
        const auto otherRange = other.timelineRange();
        if (otherRange.has_value() && candidateRange.overlaps(*otherRange)) {
            return Result<void>::failure(ErrorCode::Overlap, "Move would overlap another clip.");
        }
    }

    if (!m_captured) {
        m_oldTrackId = loc.track->id;
        m_oldStart = loc.clip->timelineStart;
        m_duration = dur;
        m_captured = true;
    }

    if (targetTrack->id == loc.track->id) {
        loc.clip->timelineStart = m_newStart;
        loc.track->sortClips();
    } else {
        Clip moved = *loc.clip;
        moved.timelineStart = m_newStart;
        auto &oldClips = loc.track->clips;
        oldClips.erase(std::remove_if(oldClips.begin(), oldClips.end(), [this](const Clip &c) {
            return c.id == m_clipId;
        }), oldClips.end());
        targetTrack->clips.push_back(std::move(moved));
        targetTrack->sortClips();
    }
    return Result<void>::success();
}

Result<void> MoveClipCommand::undo(Project &project) {
    if (!m_captured) {
        return Result<void>::failure(ErrorCode::InvalidArgument, "Command was never executed.");
    }
    Sequence *seq = project.findSequence(m_sequenceId);
    if (seq == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Sequence not found during undo.");
    }
    auto loc = seq->findClip(m_clipId);
    if (loc.clip == nullptr || loc.track == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Clip not found during undo.");
    }
    Track *oldTrack = seq->findTrack(m_oldTrackId);
    if (oldTrack == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Original track not found during undo.");
    }

    if (oldTrack->id == loc.track->id) {
        loc.clip->timelineStart = m_oldStart;
        loc.track->sortClips();
    } else {
        Clip restored = *loc.clip;
        restored.timelineStart = m_oldStart;
        auto &curClips = loc.track->clips;
        curClips.erase(std::remove_if(curClips.begin(), curClips.end(), [this](const Clip &c) {
            return c.id == m_clipId;
        }), curClips.end());
        oldTrack->clips.push_back(std::move(restored));
        oldTrack->sortClips();
    }
    return Result<void>::success();
}

std::vector<EntityId> MoveClipCommand::affectedTrackIds() const {
    if (!m_captured) {
        return {};
    }
    const EntityId target = m_newTrackId.value_or(m_oldTrackId);
    if (target == m_oldTrackId) {
        return {m_oldTrackId};
    }
    return {m_oldTrackId, target};
}

std::optional<TimeRange> MoveClipCommand::affectedRange() const {
    if (!m_captured || !m_duration.has_value()) {
        return std::nullopt;
    }
    return mergeOptionalRanges(TimeRange{m_oldStart, *m_duration}, TimeRange{m_newStart, *m_duration});
}

TrimClipCommand::TrimClipCommand(
    EntityId sequenceId,
    EntityId clipId,
    TrimEdge edge,
    RationalTime timelineDelta
)
    : m_sequenceId(std::move(sequenceId))
    , m_clipId(std::move(clipId))
    , m_edge(edge)
    , m_delta(timelineDelta) {
}

std::string TrimClipCommand::label() const {
    return (m_edge == TrimEdge::In) ? "Trim Clip In" : "Trim Clip Out";
}

Result<void> TrimClipCommand::execute(Project &project) {
    Sequence *seq = project.findSequence(m_sequenceId);
    if (seq == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Sequence not found.");
    }
    auto loc = seq->findClip(m_clipId);
    if (loc.clip == nullptr || loc.track == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Clip not found.");
    }

    if (!m_captured) {
        if (!m_delta.isValid()) {
            return Result<void>::failure(ErrorCode::InvalidTime, "Trim delta is invalid.");
        }
        Clip candidate = *loc.clip;
        const auto sourceDelta = RationalTime::scale(m_delta, candidate.speedRatio, time::RoundingMode::Nearest);
        if (!sourceDelta.has_value()) {
            return Result<void>::failure(ErrorCode::InvalidTime, "Trim source delta overflow.");
        }

        if (m_edge == TrimEdge::In) {
            const auto newStart = RationalTime::add(candidate.timelineStart, m_delta);
            const auto newSrcStart = RationalTime::add(candidate.sourceRange.start, *sourceDelta);
            const auto newSrcDur = RationalTime::sub(candidate.sourceRange.duration, *sourceDelta);
            if (!newStart.has_value() || newStart->isNegative() ||
                !newSrcStart.has_value() || newSrcStart->isNegative() ||
                !newSrcDur.has_value() || !newSrcDur->isPositive()) {
                return Result<void>::failure(ErrorCode::InvalidTime, "Invalid head trim range.");
            }
            candidate.timelineStart = *newStart;
            candidate.sourceRange.start = *newSrcStart;
            candidate.sourceRange.duration = *newSrcDur;
        } else {
            const auto newSrcDur = RationalTime::add(candidate.sourceRange.duration, *sourceDelta);
            if (!newSrcDur.has_value() || !newSrcDur->isPositive()) {
                return Result<void>::failure(ErrorCode::InvalidTime, "Invalid tail trim duration.");
            }
            candidate.sourceRange.duration = *newSrcDur;
        }

        const auto newRange = candidate.timelineRange();
        if (!newRange.has_value() || !newRange->duration.isPositive()) {
            return Result<void>::failure(ErrorCode::InvalidTime, "Trim produced invalid timeline range.");
        }
        for (const auto &other : loc.track->clips) {
            if (other.id == m_clipId) {
                continue;
            }
            const auto otherRange = other.timelineRange();
            if (otherRange.has_value() && newRange->overlaps(*otherRange)) {
                return Result<void>::failure(ErrorCode::Overlap, "Trim would overlap an adjacent clip.");
            }
        }

        m_trackId = loc.track->id;
        m_before = *loc.clip;
        m_after = std::move(candidate);
        m_captured = true;
    }

    *loc.clip = m_after;
    loc.track->sortClips();
    return Result<void>::success();
}

Result<void> TrimClipCommand::undo(Project &project) {
    if (!m_captured) {
        return Result<void>::failure(ErrorCode::InvalidArgument, "Command was never executed.");
    }
    Sequence *seq = project.findSequence(m_sequenceId);
    if (seq == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Sequence not found during undo.");
    }
    Track *track = seq->findTrack(m_trackId);
    if (track == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Track not found during undo.");
    }
    Clip *clip = track->findClip(m_clipId);
    if (clip == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Clip not found during undo.");
    }
    *clip = m_before;
    track->sortClips();
    return Result<void>::success();
}

std::vector<EntityId> TrimClipCommand::affectedTrackIds() const {
    return m_captured ? std::vector<EntityId>{m_trackId} : std::vector<EntityId>{};
}

std::optional<TimeRange> TrimClipCommand::affectedRange() const {
    if (!m_captured) {
        return std::nullopt;
    }
    return mergeOptionalRanges(m_before.timelineRange(), m_after.timelineRange());
}

SplitClipCommand::SplitClipCommand(
    EntityId sequenceId,
    EntityId clipId,
    RationalTime splitTime,
    EntityId newRightClipId
)
    : m_sequenceId(std::move(sequenceId))
    , m_clipId(std::move(clipId))
    , m_splitTime(splitTime)
    , m_rightClipId(newRightClipId.empty() ? timeline::generateId() : std::move(newRightClipId)) {
}

Result<void> SplitClipCommand::execute(Project &project) {
    Sequence *seq = project.findSequence(m_sequenceId);
    if (seq == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Sequence not found.");
    }

    if (!m_captured) {
        auto loc = seq->findClip(m_clipId);
        if (loc.clip == nullptr || loc.track == nullptr) {
            return Result<void>::failure(ErrorCode::NotFound, "Clip not found.");
        }
        const auto range = loc.clip->timelineRange();
        const auto end = loc.clip->timelineEnd();
        if (!range.has_value() || !end.has_value() || !m_splitTime.isValid()) {
            return Result<void>::failure(ErrorCode::InvalidTime, "Invalid clip or split time.");
        }
        if (!(m_splitTime > loc.clip->timelineStart && m_splitTime < *end)) {
            return Result<void>::failure(
                ErrorCode::InvalidTime,
                "Split time must lie strictly inside the clip."
            );
        }
        if (seq->findClip(m_rightClipId).clip != nullptr) {
            return Result<void>::failure(ErrorCode::AlreadyExists, "Right split clip id already exists.");
        }

        const auto leftTimelineDur = RationalTime::sub(m_splitTime, loc.clip->timelineStart);
        if (!leftTimelineDur.has_value() || !leftTimelineDur->isPositive()) {
            return Result<void>::failure(ErrorCode::InvalidTime, "Invalid split offset.");
        }
        const auto leftSourceDur =
            RationalTime::scale(*leftTimelineDur, loc.clip->speedRatio, time::RoundingMode::Nearest);
        if (!leftSourceDur.has_value() || !leftSourceDur->isPositive()) {
            return Result<void>::failure(ErrorCode::InvalidTime, "Split leaves empty left source range.");
        }
        const auto rightSourceDur =
            RationalTime::sub(loc.clip->sourceRange.duration, *leftSourceDur);
        const auto rightSourceStart =
            RationalTime::add(loc.clip->sourceRange.start, *leftSourceDur);
        if (!rightSourceDur.has_value() || !rightSourceDur->isPositive() ||
            !rightSourceStart.has_value()) {
            return Result<void>::failure(ErrorCode::InvalidTime, "Split leaves empty right source range.");
        }

        m_trackId = loc.track->id;
        m_before = *loc.clip;

        m_left = *loc.clip;
        m_left.sourceRange.duration = *leftSourceDur;

        m_right = *loc.clip;
        m_right.id = m_rightClipId;
        m_right.sourceRange.start = *rightSourceStart;
        m_right.sourceRange.duration = *rightSourceDur;
        m_right.timelineStart = m_splitTime;
        m_right.markers.clear();  // Keep markers on left segment unless explicitly migrated.
        m_captured = true;
    }

    Track *track = seq->findTrack(m_trackId);
    if (track == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Track not found.");
    }
    Clip *clip = track->findClip(m_clipId);
    if (clip == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Clip not found.");
    }
    *clip = m_left;
    track->clips.push_back(m_right);
    track->sortClips();
    return Result<void>::success();
}

Result<void> SplitClipCommand::undo(Project &project) {
    if (!m_captured) {
        return Result<void>::failure(ErrorCode::InvalidArgument, "Command was never executed.");
    }
    Sequence *seq = project.findSequence(m_sequenceId);
    if (seq == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Sequence not found during undo.");
    }
    Track *track = seq->findTrack(m_trackId);
    if (track == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Track not found during undo.");
    }
    auto rightIt = std::find_if(track->clips.begin(), track->clips.end(), [this](const Clip &c) {
        return c.id == m_rightClipId;
    });
    if (rightIt == track->clips.end()) {
        return Result<void>::failure(ErrorCode::NotFound, "Right split clip not found during undo.");
    }
    track->clips.erase(rightIt);
    Clip *left = track->findClip(m_clipId);
    if (left == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Left split clip not found during undo.");
    }
    *left = m_before;
    track->sortClips();
    return Result<void>::success();
}

std::vector<EntityId> SplitClipCommand::affectedTrackIds() const {
    return m_captured ? std::vector<EntityId>{m_trackId} : std::vector<EntityId>{};
}

std::optional<TimeRange> SplitClipCommand::affectedRange() const {
    return m_captured ? m_before.timelineRange() : std::nullopt;
}

DeleteClipCommand::DeleteClipCommand(EntityId sequenceId, EntityId clipId, DeleteMode mode)
    : m_sequenceId(std::move(sequenceId))
    , m_clipId(std::move(clipId))
    , m_mode(mode) {
}

std::string DeleteClipCommand::label() const {
    return (m_mode == DeleteMode::Ripple) ? "Ripple Delete Clip" : "Lift Delete Clip";
}

Result<void> DeleteClipCommand::execute(Project &project) {
    Sequence *seq = project.findSequence(m_sequenceId);
    if (seq == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Sequence not found.");
    }

    if (!m_captured) {
        auto loc = seq->findClip(m_clipId);
        if (loc.clip == nullptr || loc.track == nullptr) {
            return Result<void>::failure(ErrorCode::NotFound, "Clip not found.");
        }
        const auto removedStart = loc.clip->timelineStart;
        const auto removedDur = loc.clip->timelineDuration();
        if (!removedDur.has_value()) {
            return Result<void>::failure(ErrorCode::InvalidTime, "Clip duration is invalid.");
        }

        m_trackId = loc.track->id;
        m_beforeClips = loc.track->clips;
        m_beforeTransitions = loc.track->transitions;

        m_afterClips.clear();
        m_afterClips.reserve(m_beforeClips.size());
        for (const auto &c : m_beforeClips) {
            if (c.id == m_clipId) {
                continue;
            }
            Clip copy = c;
            if (m_mode == DeleteMode::Ripple && copy.timelineStart >= removedStart) {
                const auto shifted = RationalTime::sub(copy.timelineStart, *removedDur);
                if (!shifted.has_value() || shifted->isNegative()) {
                    return Result<void>::failure(ErrorCode::InvalidTime, "Ripple shift underflow.");
                }
                copy.timelineStart = *shifted;
            }
            m_afterClips.push_back(std::move(copy));
        }

        m_afterTransitions.clear();
        for (const auto &tr : m_beforeTransitions) {
            if (tr.outgoingClipId == m_clipId || tr.incomingClipId == m_clipId) {
                continue;
            }
            m_afterTransitions.push_back(tr);
        }
        m_captured = true;
    }

    Track *track = seq->findTrack(m_trackId);
    if (track == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Track not found.");
    }
    track->clips = m_afterClips;
    track->transitions = m_afterTransitions;
    return Result<void>::success();
}

Result<void> DeleteClipCommand::undo(Project &project) {
    if (!m_captured) {
        return Result<void>::failure(ErrorCode::InvalidArgument, "Command was never executed.");
    }
    Sequence *seq = project.findSequence(m_sequenceId);
    if (seq == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Sequence not found during undo.");
    }
    Track *track = seq->findTrack(m_trackId);
    if (track == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Track not found during undo.");
    }
    track->clips = m_beforeClips;
    track->transitions = m_beforeTransitions;
    return Result<void>::success();
}

std::vector<EntityId> DeleteClipCommand::affectedTrackIds() const {
    return m_captured ? std::vector<EntityId>{m_trackId} : std::vector<EntityId>{};
}

SetClipAudioGainCommand::SetClipAudioGainCommand(
    EntityId sequenceId,
    EntityId clipId,
    double newGainDb
)
    : m_sequenceId(std::move(sequenceId))
    , m_clipId(std::move(clipId))
    , m_newGainDb(newGainDb) {
}

Result<void> SetClipAudioGainCommand::execute(Project &project) {
    if (!std::isfinite(m_newGainDb)) {
        return Result<void>::failure(ErrorCode::InvalidArgument, "Audio gain must be finite.");
    }
    Sequence *seq = project.findSequence(m_sequenceId);
    if (seq == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Sequence not found.");
    }
    auto loc = seq->findClip(m_clipId);
    if (loc.clip == nullptr || loc.track == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Clip not found.");
    }
    if (!m_captured) {
        m_trackId = loc.track->id;
        m_oldGainDb = loc.clip->audioGainDb;
        m_captured = true;
    }
    loc.clip->audioGainDb = m_newGainDb;
    return Result<void>::success();
}

Result<void> SetClipAudioGainCommand::undo(Project &project) {
    if (!m_captured) {
        return Result<void>::failure(ErrorCode::InvalidArgument, "Command was never executed.");
    }
    Sequence *seq = project.findSequence(m_sequenceId);
    if (seq == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Sequence not found during undo.");
    }
    auto loc = seq->findClip(m_clipId);
    if (loc.clip == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Clip not found during undo.");
    }
    loc.clip->audioGainDb = m_oldGainDb;
    return Result<void>::success();
}

bool SetClipAudioGainCommand::tryMergeWith(const IEditCommand &next) {
    const auto *other = dynamic_cast<const SetClipAudioGainCommand *>(&next);
    if (other == nullptr) {
        return false;
    }
    if (m_sequenceId != other->m_sequenceId || m_clipId != other->m_clipId) {
        return false;
    }
    m_newGainDb = other->m_newGainDb;
    return true;
}

std::vector<EntityId> SetClipAudioGainCommand::affectedTrackIds() const {
    return m_captured ? std::vector<EntityId>{m_trackId} : std::vector<EntityId>{};
}

SetClipTransformCommand::SetClipTransformCommand(
    EntityId sequenceId,
    EntityId clipId,
    Transform newTransform
)
    : m_sequenceId(std::move(sequenceId))
    , m_clipId(std::move(clipId))
    , m_newTransform(newTransform) {
}

Result<void> SetClipTransformCommand::execute(Project &project) {
    const auto &t = m_newTransform;
    if (!std::isfinite(t.positionX) || !std::isfinite(t.positionY) ||
        !std::isfinite(t.scaleX) || !std::isfinite(t.scaleY) ||
        !std::isfinite(t.rotationDeg) || !std::isfinite(t.opacity) ||
        !std::isfinite(t.cropLeft) || !std::isfinite(t.cropRight) ||
        !std::isfinite(t.cropTop) || !std::isfinite(t.cropBottom)) {
        return Result<void>::failure(ErrorCode::InvalidArgument, "Transform values must be finite.");
    }
    Sequence *seq = project.findSequence(m_sequenceId);
    if (seq == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Sequence not found.");
    }
    auto loc = seq->findClip(m_clipId);
    if (loc.clip == nullptr || loc.track == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Clip not found.");
    }
    if (!m_captured) {
        m_trackId = loc.track->id;
        m_oldTransform = loc.clip->transform;
        m_captured = true;
    }
    loc.clip->transform = m_newTransform;
    return Result<void>::success();
}

Result<void> SetClipTransformCommand::undo(Project &project) {
    if (!m_captured) {
        return Result<void>::failure(ErrorCode::InvalidArgument, "Command was never executed.");
    }
    Sequence *seq = project.findSequence(m_sequenceId);
    if (seq == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Sequence not found during undo.");
    }
    auto loc = seq->findClip(m_clipId);
    if (loc.clip == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Clip not found during undo.");
    }
    loc.clip->transform = m_oldTransform;
    return Result<void>::success();
}

bool SetClipTransformCommand::tryMergeWith(const IEditCommand &next) {
    const auto *other = dynamic_cast<const SetClipTransformCommand *>(&next);
    if (other == nullptr) {
        return false;
    }
    if (m_sequenceId != other->m_sequenceId || m_clipId != other->m_clipId) {
        return false;
    }
    m_newTransform = other->m_newTransform;
    return true;
}

std::vector<EntityId> SetClipTransformCommand::affectedTrackIds() const {
    return m_captured ? std::vector<EntityId>{m_trackId} : std::vector<EntityId>{};
}

AddTransitionCommand::AddTransitionCommand(
    EntityId sequenceId,
    EntityId trackId,
    Transition transition
)
    : m_sequenceId(std::move(sequenceId))
    , m_trackId(std::move(trackId))
    , m_transition(std::move(transition)) {
    if (m_transition.id.empty()) {
        m_transition.id = timeline::generateId();
    }
}

Result<void> AddTransitionCommand::execute(Project &project) {
    Sequence *seq = project.findSequence(m_sequenceId);
    if (seq == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Sequence not found.");
    }
    Track *track = seq->findTrack(m_trackId);
    if (track == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Track not found.");
    }
    if (track->findTransition(m_transition.id) != nullptr) {
        return Result<void>::failure(ErrorCode::AlreadyExists, "Transition already exists.");
    }
    track->transitions.push_back(m_transition);
    return Result<void>::success();
}

Result<void> AddTransitionCommand::undo(Project &project) {
    Sequence *seq = project.findSequence(m_sequenceId);
    if (seq == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Sequence not found during undo.");
    }
    Track *track = seq->findTrack(m_trackId);
    if (track == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Track not found during undo.");
    }
    auto it = std::find_if(
        track->transitions.begin(),
        track->transitions.end(),
        [this](const Transition &t) { return t.id == m_transition.id; }
    );
    if (it == track->transitions.end()) {
        return Result<void>::failure(ErrorCode::NotFound, "Transition not found during undo.");
    }
    track->transitions.erase(it);
    return Result<void>::success();
}

AddSequenceMarkerCommand::AddSequenceMarkerCommand(EntityId sequenceId, Marker marker)
    : m_sequenceId(std::move(sequenceId))
    , m_marker(std::move(marker)) {
    if (m_marker.id.empty()) {
        m_marker.id = timeline::generateId();
    }
}

Result<void> AddSequenceMarkerCommand::execute(Project &project) {
    Sequence *seq = project.findSequence(m_sequenceId);
    if (seq == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Sequence not found.");
    }
    for (const auto &m : seq->markers) {
        if (m.id == m_marker.id) {
            return Result<void>::failure(ErrorCode::AlreadyExists, "Marker already exists.");
        }
    }
    seq->markers.push_back(m_marker);
    return Result<void>::success();
}

Result<void> AddSequenceMarkerCommand::undo(Project &project) {
    Sequence *seq = project.findSequence(m_sequenceId);
    if (seq == nullptr) {
        return Result<void>::failure(ErrorCode::NotFound, "Sequence not found during undo.");
    }
    auto it = std::find_if(seq->markers.begin(), seq->markers.end(), [this](const Marker &m) {
        return m.id == m_marker.id;
    });
    if (it == seq->markers.end()) {
        return Result<void>::failure(ErrorCode::NotFound, "Marker not found during undo.");
    }
    seq->markers.erase(it);
    return Result<void>::success();
}

}  // namespace studioflow::commands
