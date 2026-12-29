#include "timeline/Model.h"

#include <algorithm>

namespace studioflow::timeline {

std::optional<RationalTime> Clip::timelineDuration() const noexcept {
    if (!sourceRange.duration.isValid() || !speedRatio.isPositive()) {
        return std::nullopt;
    }
    const RationalRate invSpeed{speedRatio.den, speedRatio.num};
    return RationalTime::scale(sourceRange.duration, invSpeed, time::RoundingMode::Nearest);
}

std::optional<RationalTime> Clip::timelineEnd() const noexcept {
    const auto dur = timelineDuration();
    if (!timelineStart.isValid() || !dur.has_value()) {
        return std::nullopt;
    }
    return RationalTime::add(timelineStart, *dur);
}

std::optional<TimeRange> Clip::timelineRange() const noexcept {
    const auto dur = timelineDuration();
    if (!timelineStart.isValid() || !dur.has_value()) {
        return std::nullopt;
    }
    TimeRange range{timelineStart, *dur};
    if (!range.isValid()) {
        return std::nullopt;
    }
    return range;
}

const Clip *Track::findClip(const EntityId &clipId) const noexcept {
    for (const auto &clip : clips) {
        if (clip.id == clipId) {
            return &clip;
        }
    }
    return nullptr;
}

Clip *Track::findClip(const EntityId &clipId) noexcept {
    for (auto &clip : clips) {
        if (clip.id == clipId) {
            return &clip;
        }
    }
    return nullptr;
}

const Clip *Track::clipAt(const RationalTime &t) const noexcept {
    if (!t.isValid() || clips.empty()) {
        return nullptr;
    }
    // Find first clip with timelineStart > t, then inspect the preceding clip.
    auto it = std::upper_bound(
        clips.begin(),
        clips.end(),
        t,
        [](const RationalTime &target, const Clip &clip) {
            return target < clip.timelineStart;
        }
    );
    if (it == clips.begin()) {
        return nullptr;
    }
    --it;
    const auto range = it->timelineRange();
    if (range.has_value() && range->contains(t)) {
        return &(*it);
    }
    return nullptr;
}

void Track::sortClips() {
    std::stable_sort(clips.begin(), clips.end(), [](const Clip &a, const Clip &b) {
        return a.timelineStart < b.timelineStart;
    });
}

const Transition *Track::findTransition(const EntityId &transitionId) const noexcept {
    for (const auto &tr : transitions) {
        if (tr.id == transitionId) {
            return &tr;
        }
    }
    return nullptr;
}

const Track *Sequence::findTrack(const EntityId &trackId) const noexcept {
    for (const auto &track : tracks) {
        if (track.id == trackId) {
            return &track;
        }
    }
    return nullptr;
}

Track *Sequence::findTrack(const EntityId &trackId) noexcept {
    for (auto &track : tracks) {
        if (track.id == trackId) {
            return &track;
        }
    }
    return nullptr;
}

Sequence::ClipLocation Sequence::findClip(const EntityId &clipId) noexcept {
    for (auto &track : tracks) {
        if (Clip *clip = track.findClip(clipId)) {
            return ClipLocation{&track, clip};
        }
    }
    return ClipLocation{};
}

Sequence::ConstClipLocation Sequence::findClip(const EntityId &clipId) const noexcept {
    for (const auto &track : tracks) {
        if (const Clip *clip = track.findClip(clipId)) {
            return ConstClipLocation{&track, clip};
        }
    }
    return ConstClipLocation{};
}

RationalTime Sequence::duration() const noexcept {
    RationalTime maxEnd = RationalTime::zero(frameRate.isPositive() ? frameRate.num : 1);
    for (const auto &track : tracks) {
        if (track.clips.empty()) {
            continue;
        }
        const auto endOpt = track.clips.back().timelineEnd();
        if (endOpt.has_value() && *endOpt > maxEnd) {
            maxEnd = *endOpt;
        }
    }
    return maxEnd;
}

const AssetEntry *Project::findAsset(const EntityId &assetId) const noexcept {
    for (const auto &asset : assets) {
        if (asset.id == assetId) {
            return &asset;
        }
    }
    return nullptr;
}

AssetEntry *Project::findAsset(const EntityId &assetId) noexcept {
    for (auto &asset : assets) {
        if (asset.id == assetId) {
            return &asset;
        }
    }
    return nullptr;
}

const Sequence *Project::findSequence(const EntityId &sequenceId) const noexcept {
    for (const auto &seq : sequences) {
        if (seq.id == sequenceId) {
            return &seq;
        }
    }
    return nullptr;
}

Sequence *Project::findSequence(const EntityId &sequenceId) noexcept {
    for (auto &seq : sequences) {
        if (seq.id == sequenceId) {
            return &seq;
        }
    }
    return nullptr;
}

}  // namespace studioflow::timeline
