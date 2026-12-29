#pragma once

#include "time/RationalTime.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace studioflow::time {

enum class TimecodeFormat {
    NonDropFrame,  // HH:MM:SS:FF
    DropFrame,     // HH:MM:SS;FF (SMPTE 12M for 30000/1001 and 60000/1001)
    Frames,        // Integer frame count
    Milliseconds,  // HH:MM:SS.mmm
    Samples,       // Integer audio sample index
};

bool supportsDropFrame(const RationalRate &frameRate) noexcept;

// Format a non-negative RationalTime for display (formatting never alters underlying time).
std::optional<std::string> formatTimecode(
    const RationalTime &time,
    const RationalRate &frameRate,
    TimecodeFormat format = TimecodeFormat::NonDropFrame,
    int64_t sampleRate = 48000
);

// Parse SMPTE NDF (HH:MM:SS:FF) or DF (HH:MM:SS;FF) into an exact frame-aligned RationalTime.
std::optional<RationalTime> parseSmpteTimecode(
    std::string_view text,
    const RationalRate &frameRate
);

}  // namespace studioflow::time
