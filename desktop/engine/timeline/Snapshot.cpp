#include "timeline/Snapshot.h"

#include <unordered_set>

namespace studioflow::timeline {

std::shared_ptr<const SequenceSnapshot> buildSequenceSnapshot(
    const Sequence &sequence,
    uint64_t revision,
    const std::shared_ptr<const SequenceSnapshot> &previous,
    const std::vector<EntityId> &dirtyTrackIds
) {
    auto snap = std::make_shared<SequenceSnapshot>();
    snap->revision = revision;
    snap->id = sequence.id;
    snap->frameRate = sequence.frameRate;
    snap->sampleRate = sequence.sampleRate;
    snap->canvas = sequence.canvas;
    snap->tracks.reserve(sequence.tracks.size());

    std::unordered_map<EntityId, std::shared_ptr<const TrackSnapshot>> prevById;
    if (previous != nullptr && previous->id == sequence.id) {
        for (const auto &prevTrack : previous->tracks) {
            if (prevTrack != nullptr) {
                prevById.emplace(prevTrack->id, prevTrack);
            }
        }
    }

    const bool useDirtyList = !dirtyTrackIds.empty();
    std::unordered_set<EntityId> dirtySet(dirtyTrackIds.begin(), dirtyTrackIds.end());

    for (const auto &track : sequence.tracks) {
        if (useDirtyList && !dirtySet.contains(track.id)) {
            if (auto it = prevById.find(track.id); it != prevById.end()) {
                snap->tracks.push_back(it->second);
                continue;
            }
        }
        auto ts = std::make_shared<TrackSnapshot>();
        ts->id = track.id;
        ts->kind = track.kind;
        ts->enabled = track.enabled;
        ts->muted = track.muted;
        ts->solo = track.solo;
        ts->volumeDb = track.volumeDb;
        ts->pan = track.pan;
        ts->clips = track.clips;
        ts->transitions = track.transitions;
        snap->tracks.push_back(std::move(ts));
    }

    return snap;
}

}  // namespace studioflow::timeline
