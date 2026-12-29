#pragma once

#include "common/CommonTypes.h"
#include "media/MediaErrors.h"
#include "time/RationalTime.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace studioflow::media {

using time::RationalRate;
using time::RationalTime;

enum class MediaAvailability {
    PendingProbe,
    Online,
    ProxyOnly,
    Offline,
    ModifiedOnDisk,
    Error,
};

enum class DerivedArtifactKind {
    PosterThumbnail,
    Waveform,
    FullSha256,
};

enum class DerivedArtifactState {
    NotRequested,
    Queued,
    Running,
    Ready,
    Failed,
    Cancelled,
};

struct DerivedArtifactStatus {
    DerivedArtifactState state = DerivedArtifactState::NotRequested;
    std::string cacheKey;
    std::string lastError;
};

enum class ContainerKind {
    Unknown,
    Mp4,
    Mov,
    Mkv,
    Webm,
    Wav,
    Flac,
    Mp3,
    Mxf,
    Png,
    Jpeg,
    Tiff,
    Webp,
};

struct VideoStreamInfo {
    int streamIndex = -1;
    std::string codec;
    std::string profile;
    std::string pixelFormat;
    int width = 0;
    int height = 0;
    RationalRate sar{1, 1};
    int rotationDeg = 0;
    RationalRate avgFrameRate{0, 1};
    RationalRate realFrameRate{0, 1};
    RationalTime timeBase{1, 1};
    std::string colorPrimaries;
    std::string colorTransfer;
    std::string colorMatrix;
    std::string colorRange;
    bool isHdr = false;
    bool isVfr = false;
    int64_t bitrateBps = 0;
};

struct AudioStreamInfo {
    int streamIndex = -1;
    std::string codec;
    std::string sampleFormat;
    int sampleRate = 0;
    int channels = 0;
    std::string channelLayout;
    int64_t bitrateBps = 0;
    std::string language;
};

struct SubtitleStreamInfo {
    int streamIndex = -1;
    std::string codec;
    std::string language;
    bool isDefault = false;
    bool isForced = false;
};

struct MediaMetadata {
    ContainerKind container = ContainerKind::Unknown;
    std::string containerName;
    std::optional<RationalTime> duration;
    int64_t bitrateBps = 0;
    std::string startTimecode;
    std::vector<VideoStreamInfo> videoStreams;
    std::vector<AudioStreamInfo> audioStreams;
    std::vector<SubtitleStreamInfo> subtitleStreams;

    bool hasVideo() const noexcept { return !videoStreams.empty(); }
    bool hasAudio() const noexcept { return !audioStreams.empty(); }
};

struct MediaFingerprint {
    int64_t sizeBytes = 0;
    int64_t mtimeUtcMs = 0;
    // Candidate / duplicate-hint hash (size + first/mid/last 64 KiB). NEVER proof of equality.
    std::string fastHash;
    // Authoritative content identity & cache validation hash (computed on Heavy Lane).
    std::string fullSha256;
};

enum class PixelFormat {
    Rgb24,
    Rgba8,
};

struct ImageBuffer {
    int width = 0;
    int height = 0;
    int strideBytes = 0;
    PixelFormat format = PixelFormat::Rgba8;
    std::vector<uint8_t> pixels;

    bool isValid() const noexcept {
        return width > 0 && height > 0 && strideBytes > 0 &&
               pixels.size() >= static_cast<size_t>(strideBytes) * static_cast<size_t>(height);
    }
};

struct WaveformStats {
    uint32_t sampleRate = 0;
    uint32_t channels = 0;
    uint64_t totalFrames = 0;
    uint32_t numLevels = 0;
    uint64_t fileSizeBytes = 0;
};

struct AssetRecord {
    EntityId id;
    std::optional<EntityId> backendAssetId;
    std::string displayName;
    // File path / URI is location only, never asset identity.
    std::string canonicalPath;
    std::string uri;
    std::string relativeHint;
    std::string proxyPath;

    MediaAvailability availability = MediaAvailability::PendingProbe;
    MediaDiagnosticCode lastDiagnostic = MediaDiagnosticCode::None;
    std::string lastError;

    MediaFingerprint fingerprint;
    std::optional<MediaMetadata> metadata;

    // Derived artifacts tracked independently from primary MediaAvailability.
    DerivedArtifactStatus posterThumbnail;
    DerivedArtifactStatus waveform;
    DerivedArtifactStatus fullSha256;
};

enum class DuplicatePolicy {
    Skip,
    ReuseExisting,
    ImportNew,
};

enum class ImportStage {
    Queued,
    Validating,
    HashingFast,
    Probing,
    Registered,
    GeneratingDerived,
    Completed,
    Failed,
    Cancelled,
};

struct ImportEvent {
    EntityId jobId;
    EntityId assetId;
    std::string path;
    ImportStage stage = ImportStage::Queued;
    std::optional<DerivedArtifactKind> artifactKind;
    float progress = 0.0f;
    MediaDiagnosticCode diagnostic = MediaDiagnosticCode::None;
    std::string message;
};

struct ValidationResult {
    std::string canonicalPath;
    std::string uri;
    int64_t sizeBytes = 0;
    int64_t mtimeUtcMs = 0;
    ContainerKind detectedContainer = ContainerKind::Unknown;
    MediaDiagnosticCode diagnostic = MediaDiagnosticCode::None;
    std::string message;
};

}  // namespace studioflow::media
