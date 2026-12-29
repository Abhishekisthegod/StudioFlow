#pragma once

#include "media/MediaTypes.h"

#include <QString>

#include <chrono>
#include <functional>
#include <optional>
#include <stop_token>
#include <string>

namespace studioflow::media {

struct CancelToken {
    std::stop_token stopToken;
    // Optional absolute deadline; default (epoch) means no timeout.
    std::chrono::steady_clock::time_point deadline{};

    bool isCancelled() const noexcept {
        if (stopToken.stop_requested()) {
            return true;
        }
        if (deadline.time_since_epoch().count() != 0 &&
            std::chrono::steady_clock::now() >= deadline) {
            return true;
        }
        return false;
    }

    bool isTimedOut() const noexcept {
        return deadline.time_since_epoch().count() != 0 &&
               std::chrono::steady_clock::now() >= deadline;
    }
};

class IMediaProber {
public:
    virtual ~IMediaProber() = default;
    virtual Result<MediaMetadata> probe(
        const std::string &utf8Path,
        const CancelToken &cancel
    ) = 0;
};

class IThumbnailGenerator {
public:
    virtual ~IThumbnailGenerator() = default;
    virtual Result<ImageBuffer> generate(
        const std::string &utf8Path,
        std::optional<RationalTime> sourceTime,
        int targetMaxHeight,
        const CancelToken &cancel
    ) = 0;
};

class IWaveformGenerator {
public:
    virtual ~IWaveformGenerator() = default;
    virtual Result<WaveformStats> generateToFile(
        const std::string &utf8Path,
        int audioStreamIndex,
        const QString &outputSfpkPath,
        const CancelToken &cancel,
        std::function<void(float progress)> onProgress = {}
    ) = 0;
};

}  // namespace studioflow::media
