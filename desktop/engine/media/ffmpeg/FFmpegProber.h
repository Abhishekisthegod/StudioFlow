#pragma once

#include "media/Interfaces.h"

namespace studioflow::media::ffmpeg {

// Optional LGPL FFmpeg implementation of IMediaProber.
// Public header intentionally contains zero FFmpeg includes.
class FFmpegProber final : public IMediaProber {
public:
    Result<MediaMetadata> probe(
        const std::string &utf8Path,
        const CancelToken &cancel
    ) override;
};

}  // namespace studioflow::media::ffmpeg
