#pragma once

#include "media/Interfaces.h"

namespace studioflow::media::ffmpeg {

// Optional LGPL FFmpeg implementation of IWaveformGenerator.
// Single-pass streaming min/max peak extractor persisting atomically via .sfpk v1.
// Public header intentionally contains zero FFmpeg includes.
class FFmpegWaveformer final : public IWaveformGenerator {
public:
    Result<WaveformStats> generateToFile(
        const std::string &utf8Path,
        int audioStreamIndex,
        const QString &outputSfpkPath,
        const CancelToken &cancel,
        std::function<void(float progress)> onProgress = {}
    ) override;
};

}  // namespace studioflow::media::ffmpeg
