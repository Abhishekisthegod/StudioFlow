#pragma once

#include "time/RationalTime.h"
#include "timeline/Types.h"

#include <QJsonObject>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace studioflow::timeline {

using time::RationalRate;
using time::RationalTime;
using time::TimeRange;

enum class MediaAvailability {
    PendingProbe,
    Online,
    ProxyOnly,
    Offline,
    Error,
};

enum class TrackKind {
    Video,
    Audio,
    Subtitle,
};

enum class TransitionKind {
    CrossDissolve,
    DipToBlack,
    Wipe,
};

struct AssetFingerprint {
    int64_t sizeBytes = 0;
    std::string fastHash;      // Partial hash (first/mid/last blocks)
    std::string checksumSha256;
};

struct MediaProbeInfo {
    std::optional<RationalRate> frameRate;
    std::optional<TimeRange> durationRange;
    int width = 0;
    int height = 0;
    int sampleRate = 0;
    int audioChannels = 0;
    std::string codec;
    std::string colorSpace;
    bool isVfr = false;
    bool hasVideo = false;
    bool hasAudio = false;
};

struct AssetEntry {
    EntityId id;
    std::optional<EntityId> backendAssetId;
    std::string displayName;
    std::string uri;
    std::string relativeHint;
    std::string proxyUri;
    MediaAvailability availability = MediaAvailability::PendingProbe;
    AssetFingerprint fingerprint;
    MediaProbeInfo probe;
    QJsonObject extraFields;
};

struct Transform {
    double positionX = 0.0;
    double positionY = 0.0;
    double scaleX = 1.0;
    double scaleY = 1.0;
    double rotationDeg = 0.0;
    double opacity = 1.0;
    double cropLeft = 0.0;
    double cropRight = 0.0;
    double cropTop = 0.0;
    double cropBottom = 0.0;

    bool operator==(const Transform &other) const = default;
};

struct Marker {
    EntityId id;
    std::string name;
    RationalTime position = RationalTime::zero();
    RationalTime duration = RationalTime::zero();
    std::string colorHex = "#3B82F6";
    std::string note;
    QJsonObject extraFields;
};

struct MediaRef {
    enum class Kind { Asset, Sequence };

    Kind kind = Kind::Asset;
    EntityId id;

    static MediaRef forAsset(EntityId assetId) {
        return MediaRef{Kind::Asset, std::move(assetId)};
    }
    static MediaRef forSequence(EntityId sequenceId) {
        return MediaRef{Kind::Sequence, std::move(sequenceId)};
    }

    bool operator==(const MediaRef &other) const = default;
};

struct Clip {
    EntityId id;
    std::string name;
    MediaRef mediaRef;
    TimeRange sourceRange{RationalTime::zero(), RationalTime{1, 1}};
    RationalTime timelineStart = RationalTime::zero();
    RationalRate speedRatio{1, 1};
    std::optional<EntityId> linkGroupId;
    bool enabled = true;
    Transform transform;
    double audioGainDb = 0.0;
    std::string colorLabel;
    std::vector<Marker> markers;
    QJsonObject extraFields;

    // Exact duration occupied on the sequence timeline: source_range.duration / speed_ratio.
    std::optional<RationalTime> timelineDuration() const noexcept;
    std::optional<RationalTime> timelineEnd() const noexcept;
    std::optional<TimeRange> timelineRange() const noexcept;
};

struct Transition {
    EntityId id;
    EntityId outgoingClipId;
    EntityId incomingClipId;
    TransitionKind kind = TransitionKind::CrossDissolve;
    RationalTime duration = RationalTime::zero();
    QJsonObject extraFields;
};

struct Track {
    EntityId id;
    TrackKind kind = TrackKind::Video;
    std::string name;
    bool enabled = true;
    bool locked = false;
    bool muted = false;
    bool solo = false;
    double volumeDb = 0.0;
    double pan = 0.0;
    // Maintained sorted by timelineStart and strictly non-overlapping.
    std::vector<Clip> clips;
    std::vector<Transition> transitions;
    QJsonObject extraFields;

    const Clip *findClip(const EntityId &clipId) const noexcept;
    Clip *findClip(const EntityId &clipId) noexcept;

    // Binary search for the unique clip whose [timelineStart, timelineEnd) contains t.
    const Clip *clipAt(const RationalTime &t) const noexcept;

    // Keeps clips sorted by timelineStart.
    void sortClips();

    const Transition *findTransition(const EntityId &transitionId) const noexcept;
};

struct CanvasSize {
    int width = 3840;
    int height = 2160;

    bool operator==(const CanvasSize &other) const = default;
};

struct Sequence {
    EntityId id;
    std::string name;
    RationalRate frameRate{24, 1};
    int32_t sampleRate = 48000;
    std::string channelLayout = "stereo";
    CanvasSize canvas;
    std::string colorSpace = "bt709";
    RationalTime startTimecode = RationalTime::zero(24);
    std::vector<Track> tracks;
    std::vector<Marker> markers;
    QJsonObject extraFields;

    const Track *findTrack(const EntityId &trackId) const noexcept;
    Track *findTrack(const EntityId &trackId) noexcept;

    struct ClipLocation {
        Track *track = nullptr;
        Clip *clip = nullptr;
    };
    struct ConstClipLocation {
        const Track *track = nullptr;
        const Clip *clip = nullptr;
    };

    ClipLocation findClip(const EntityId &clipId) noexcept;
    ConstClipLocation findClip(const EntityId &clipId) const noexcept;

    // Maximum timelineEnd across all tracks (zero if empty).
    RationalTime duration() const noexcept;
};

struct Project {
    EntityId id;
    std::string name;
    std::vector<AssetEntry> assets;
    std::vector<Sequence> sequences;
    std::string createdAt;  // ISO 8601 UTC
    std::string updatedAt;  // ISO 8601 UTC
    QJsonObject extraFields;

    const AssetEntry *findAsset(const EntityId &assetId) const noexcept;
    AssetEntry *findAsset(const EntityId &assetId) noexcept;

    const Sequence *findSequence(const EntityId &sequenceId) const noexcept;
    Sequence *findSequence(const EntityId &sequenceId) noexcept;
};

}  // namespace studioflow::timeline
