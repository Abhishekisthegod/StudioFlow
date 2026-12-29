#pragma once

#include "media/Interfaces.h"
#include "media/ffmpeg/FFmpegRaii.h"

#include <string>

namespace studioflow::media::ffmpeg {

struct InterruptState {
    const CancelToken *cancel = nullptr;
    bool timedOut = false;
    bool cancelled = false;
};

// FFmpeg AVIOInterruptCB callback wired to CancelToken. Returns 1 to abort blocking I/O.
int interruptCallback(void *opaque) noexcept;

// Converts an FFmpeg negative error code to a human-readable string.
std::string avErrorString(int errnum);

// Maps an FFmpeg open/read/seek error code (respecting InterruptState) to common::ErrorCode.
ErrorCode classifyAvError(int errnum, const InterruptState &interrupt) noexcept;

// Opens an input container with interrupt callback and bounded probesize/analyzeduration.
Result<AVFormatContextPtr> openInputContext(
    const std::string &utf8Path,
    InterruptState &interrupt,
    int64_t probeSizeBytes = 10LL * 1024LL * 1024LL,
    int64_t analyzeDurationUs = 5LL * AV_TIME_BASE
);

// Converts a UTF-8 path to the form expected by FFmpeg on Windows (handles long paths \\?\).
std::string toFfmpegPathUtf8(const std::string &utf8Path);

// Normalizes a display-matrix rotation angle in degrees to {0, 90, 180, 270}.
int normalizeRotationDeg(double rawDegrees) noexcept;

// Extracts rotation angle from AVCodecParameters coded_side_data (0 if absent).
int extractDisplayRotation(const AVCodecParameters *codecpar) noexcept;

// Maps FFmpeg container short name + path fallback to ContainerKind.
ContainerKind mapContainerKind(const char *iformatName, const std::string &utf8Path);

// True if color transfer indicates HDR (PQ / HLG).
bool isHdrTransfer(AVColorTransferCharacteristic trc) noexcept;

// Converts a positive AVRational into RationalRate (returns {0, 1} if invalid).
RationalRate toRationalRate(AVRational r) noexcept;

}  // namespace studioflow::media::ffmpeg
