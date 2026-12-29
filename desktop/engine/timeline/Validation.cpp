#include "timeline/Validation.h"

#include <cmath>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace studioflow::timeline {

namespace {

bool isFiniteTransform(const Transform &t) noexcept {
    return std::isfinite(t.positionX) && std::isfinite(t.positionY) &&
           std::isfinite(t.scaleX) && std::isfinite(t.scaleY) &&
           std::isfinite(t.rotationDeg) && std::isfinite(t.opacity) &&
           std::isfinite(t.cropLeft) && std::isfinite(t.cropRight) &&
           std::isfinite(t.cropTop) && std::isfinite(t.cropBottom);
}

enum class VisitState { Unvisited, Visiting, Done };

bool dfsCycle(
    const Project &project,
    const EntityId &seqId,
    std::unordered_map<EntityId, VisitState> &state
) {
    auto it = state.find(seqId);
    if (it != state.end()) {
        if (it->second == VisitState::Visiting) {
            return true;
        }
        if (it->second == VisitState::Done) {
            return false;
        }
    }

    const Sequence *seq = project.findSequence(seqId);
    if (seq == nullptr) {
        return false;
    }

    state[seqId] = VisitState::Visiting;
    for (const auto &track : seq->tracks) {
        for (const auto &clip : track.clips) {
            if (clip.mediaRef.kind == MediaRef::Kind::Sequence) {
                if (dfsCycle(project, clip.mediaRef.id, state)) {
                    return true;
                }
            }
        }
    }
    state[seqId] = VisitState::Done;
    return false;
}

}  // namespace

std::string ValidationReport::summary() const {
    if (issues.empty()) {
        return "ok";
    }
    std::ostringstream oss;
    for (size_t i = 0; i < issues.size(); ++i) {
        if (i > 0) {
            oss << "; ";
        }
        if (!issues[i].entityId.empty()) {
            oss << "[" << issues[i].entityId << "] ";
        }
        oss << issues[i].message;
    }
    return oss.str();
}

ValidationReport validateTrack(const Track &track, const Project *ownerProject) {
    ValidationReport report;
    if (track.id.empty()) {
        report.issues.push_back({ErrorCode::InvalidArgument, "", "Track id must not be empty."});
    }
    if (!std::isfinite(track.volumeDb) || !std::isfinite(track.pan)) {
        report.issues.push_back({ErrorCode::InvariantViolation, track.id, "Track audio parameters must be finite."});
    }

    std::unordered_set<EntityId> clipIds;
    std::optional<RationalTime> prevEnd;
    EntityId prevClipId;

    for (const auto &clip : track.clips) {
        if (clip.id.empty()) {
            report.issues.push_back({ErrorCode::InvalidArgument, track.id, "Clip id must not be empty."});
            continue;
        }
        if (!clipIds.insert(clip.id).second) {
            report.issues.push_back({ErrorCode::AlreadyExists, clip.id, "Duplicate clip id on track."});
        }
        if (!clip.speedRatio.isPositive()) {
            report.issues.push_back({ErrorCode::InvalidTime, clip.id, "Clip speed_ratio must be strictly positive."});
        }
        if (!clip.sourceRange.isValid() || !clip.sourceRange.duration.isPositive()) {
            report.issues.push_back({ErrorCode::InvalidTime, clip.id, "Clip source_range duration must be positive."});
        }
        if (!clip.timelineStart.isValid() || clip.timelineStart.isNegative()) {
            report.issues.push_back({ErrorCode::InvalidTime, clip.id, "Clip timeline_start must be valid and non-negative."});
        }
        if (!isFiniteTransform(clip.transform) || !std::isfinite(clip.audioGainDb)) {
            report.issues.push_back({ErrorCode::InvariantViolation, clip.id, "Clip transform and gain must be finite."});
        }

        const auto dur = clip.timelineDuration();
        const auto end = clip.timelineEnd();
        if (!dur.has_value() || !dur->isPositive() || !end.has_value()) {
            report.issues.push_back({ErrorCode::InvalidTime, clip.id, "Clip timeline duration/end overflow or invalid."});
        } else {
            if (prevEnd.has_value() && clip.timelineStart < *prevEnd) {
                report.issues.push_back({
                    ErrorCode::Overlap,
                    clip.id,
                    "Clip overlaps preceding clip '" + prevClipId + "' on track '" + track.id + "'.",
                });
            }
            prevEnd = end;
            prevClipId = clip.id;
        }

        if (clip.mediaRef.id.empty()) {
            report.issues.push_back({ErrorCode::InvalidArgument, clip.id, "Clip mediaRef id must not be empty."});
        } else if (ownerProject != nullptr) {
            if (clip.mediaRef.kind == MediaRef::Kind::Asset &&
                ownerProject->findAsset(clip.mediaRef.id) == nullptr) {
                report.issues.push_back({
                    ErrorCode::NotFound,
                    clip.id,
                    "Clip references missing asset '" + clip.mediaRef.id + "'.",
                });
            } else if (clip.mediaRef.kind == MediaRef::Kind::Sequence &&
                       ownerProject->findSequence(clip.mediaRef.id) == nullptr) {
                report.issues.push_back({
                    ErrorCode::NotFound,
                    clip.id,
                    "Clip references missing nested sequence '" + clip.mediaRef.id + "'.",
                });
            }
        }
    }

    std::unordered_set<EntityId> transitionIds;
    for (const auto &tr : track.transitions) {
        if (tr.id.empty()) {
            report.issues.push_back({ErrorCode::InvalidArgument, track.id, "Transition id must not be empty."});
        } else if (!transitionIds.insert(tr.id).second) {
            report.issues.push_back({ErrorCode::AlreadyExists, tr.id, "Duplicate transition id on track."});
        }
        if (!tr.duration.isValid() || !tr.duration.isPositive()) {
            report.issues.push_back({ErrorCode::InvalidTime, tr.id, "Transition duration must be positive."});
        }
        if (!clipIds.contains(tr.outgoingClipId) || !clipIds.contains(tr.incomingClipId)) {
            report.issues.push_back({
                ErrorCode::NotFound,
                tr.id,
                "Transition references clip not present on track '" + track.id + "'.",
            });
        }
        if (tr.outgoingClipId == tr.incomingClipId) {
            report.issues.push_back({
                ErrorCode::InvariantViolation,
                tr.id,
                "Transition outgoing and incoming clips must differ.",
            });
        }
    }

    return report;
}

ValidationReport validateSequence(const Sequence &sequence, const Project *ownerProject) {
    ValidationReport report;
    if (sequence.id.empty()) {
        report.issues.push_back({ErrorCode::InvalidArgument, "", "Sequence id must not be empty."});
    }
    if (!sequence.frameRate.isPositive()) {
        report.issues.push_back({ErrorCode::InvalidTime, sequence.id, "Sequence frame_rate must be positive."});
    }
    if (sequence.sampleRate <= 0) {
        report.issues.push_back({ErrorCode::InvalidArgument, sequence.id, "Sequence sample_rate must be positive."});
    }
    if (sequence.canvas.width <= 0 || sequence.canvas.height <= 0) {
        report.issues.push_back({ErrorCode::InvalidArgument, sequence.id, "Sequence canvas dimensions must be positive."});
    }
    if (!sequence.startTimecode.isValid() || sequence.startTimecode.isNegative()) {
        report.issues.push_back({ErrorCode::InvalidTime, sequence.id, "Sequence start_timecode must be valid and non-negative."});
    }

    std::unordered_set<EntityId> trackIds;
    std::unordered_set<EntityId> globalClipIds;
    for (const auto &track : sequence.tracks) {
        if (!trackIds.insert(track.id).second) {
            report.issues.push_back({ErrorCode::AlreadyExists, track.id, "Duplicate track id in sequence."});
        }
        for (const auto &clip : track.clips) {
            if (!clip.id.empty() && !globalClipIds.insert(clip.id).second) {
                report.issues.push_back({ErrorCode::AlreadyExists, clip.id, "Duplicate clip id across sequence tracks."});
            }
        }
        const ValidationReport tr = validateTrack(track, ownerProject);
        report.issues.insert(report.issues.end(), tr.issues.begin(), tr.issues.end());
    }

    return report;
}

bool hasSequenceCycle(const Project &project) {
    std::unordered_map<EntityId, VisitState> state;
    for (const auto &seq : project.sequences) {
        if (dfsCycle(project, seq.id, state)) {
            return true;
        }
    }
    return false;
}

ValidationReport validateProject(const Project &project) {
    ValidationReport report;
    if (project.id.empty()) {
        report.issues.push_back({ErrorCode::InvalidArgument, "", "Project id must not be empty."});
    }

    std::unordered_set<EntityId> assetIds;
    for (const auto &asset : project.assets) {
        if (asset.id.empty()) {
            report.issues.push_back({ErrorCode::InvalidArgument, "", "Asset id must not be empty."});
        } else if (!assetIds.insert(asset.id).second) {
            report.issues.push_back({ErrorCode::AlreadyExists, asset.id, "Duplicate asset id in project."});
        }
    }

    std::unordered_set<EntityId> sequenceIds;
    for (const auto &seq : project.sequences) {
        if (!sequenceIds.insert(seq.id).second) {
            report.issues.push_back({ErrorCode::AlreadyExists, seq.id, "Duplicate sequence id in project."});
        }
        const ValidationReport sr = validateSequence(seq, &project);
        report.issues.insert(report.issues.end(), sr.issues.begin(), sr.issues.end());
    }

    if (hasSequenceCycle(project)) {
        report.issues.push_back({
            ErrorCode::CycleDetected,
            project.id,
            "Cycle detected in nested sequence references.",
        });
    }

    return report;
}

}  // namespace studioflow::timeline
