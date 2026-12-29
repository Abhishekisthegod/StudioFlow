#pragma once

#include "media/Interfaces.h"

namespace studioflow::media::ffmpeg {

// Optional LGPL FFmpeg implementation of IThumbnailGenerator.
// Returns raw RGBA8 ImageBuffer without any Qt6::Gui dependency.
// Public header intentionally contains zero FFmpeg includes.
class FFmpegThumbnailer final : public IThumbnailGenerator {
public:
    Result<ImageBuffer> generate(
        const std::string &utf8Path,
        std::optional<RationalTime> sourceTime,
        int targetMaxHeight,
        const CancelToken &cancel
    ) override;
};

}  // namespace studioflow::media::ffmpeg
