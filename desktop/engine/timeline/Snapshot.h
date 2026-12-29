#pragma once

#include "timeline/Model.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace studioflow::timeline {

// Immutable read-only track snapshot shared safely across decode/audio/render threads.
struct TrackSnapshot {
    EntityId id;
    TrackKind kind = TrackKind::Video;
    bool enabled = true;
    bool muted = false;
    bool solo = false;
    double volumeDb = 0.0;
    double pan = 0.0;
    std::vector<Clip> clips;
    std::vector<Transition> transitions;
};

struct SequenceSnapshot {
    uint64_t revision = 0;
    EntityId id;
    RationalRate frameRate{24, 1};
    int32_t sampleRate = 48000;
    CanvasSize canvas;
    std::vector<std::shared_ptr<const TrackSnapshot>> tracks;
};

// Builds an immutable SequenceSnapshot, reusing unchanged TrackSnapshot pointers from previous.
std::shared_ptr<const SequenceSnapshot> buildSequenceSnapshot(
    const Sequence &sequence,
    uint64_t revision,
    const std::shared_ptr<const SequenceSnapshot> &previous = nullptr,
    const std::vector<EntityId> &dirtyTrackIds = {}
);

}  // namespace studioflow::timeline
