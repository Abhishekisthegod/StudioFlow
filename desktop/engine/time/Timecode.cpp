#include "time/Timecode.h"

#include <iomanip>
#include <regex>
#include <sstream>

namespace studioflow::time {

namespace {

int64_t dropFramesForRate(const RationalRate &frameRate) noexcept {
    const RationalRate r = frameRate.reduced();
    if (r.num == 30000 && r.den == 1001) {
        return 2;
    }
    if (r.num == 60000 && r.den == 1001) {
        return 4;
    }
    return 0;
}

int64_t nominalFps(const RationalRate &frameRate) noexcept {
    const auto rounded = mulDiv128(frameRate.num, 1, frameRate.den, RoundingMode::Nearest);
    return rounded.value_or(0);
}

}  // namespace

bool supportsDropFrame(const RationalRate &frameRate) noexcept {
    return dropFramesForRate(frameRate) > 0;
}

std::optional<std::string> formatTimecode(
    const RationalTime &time,
    const RationalRate &frameRate,
    TimecodeFormat format,
    int64_t sampleRate
) {
    if (!time.isValid() || time.isNegative() || !frameRate.isPositive()) {
        return std::nullopt;
    }

    if (format == TimecodeFormat::Samples) {
        const auto samples = time.toSamples(sampleRate, RoundingMode::Nearest);
        if (!samples.has_value()) {
            return std::nullopt;
        }
        return std::to_string(*samples);
    }

    if (format == TimecodeFormat::Milliseconds) {
        const auto totalMs = mulDiv128(time.value, 1000, time.timescale, RoundingMode::Nearest);
        if (!totalMs.has_value()) {
            return std::nullopt;
        }
        const int64_t ms = *totalMs % 1000;
        const int64_t totalSec = *totalMs / 1000;
        const int64_t sec = totalSec % 60;
        const int64_t totalMin = totalSec / 60;
        const int64_t min = totalMin % 60;
        const int64_t hr = totalMin / 60;

        std::ostringstream oss;
        oss << std::setfill('0')
            << std::setw(2) << hr << ':'
            << std::setw(2) << min << ':'
            << std::setw(2) << sec << '.'
            << std::setw(3) << ms;
        return oss.str();
    }

    const auto totalFramesOpt = time.toFrames(frameRate, RoundingMode::Floor);
    if (!totalFramesOpt.has_value()) {
        return std::nullopt;
    }
    const int64_t totalFrames = *totalFramesOpt;

    if (format == TimecodeFormat::Frames) {
        return std::to_string(totalFrames);
    }

    const int64_t nominal = nominalFps(frameRate);
    if (nominal <= 0) {
        return std::nullopt;
    }

    int64_t adjustedFrames = totalFrames;
    char frameSep = ':';

    if (format == TimecodeFormat::DropFrame) {
        const int64_t dropFrames = dropFramesForRate(frameRate);
        if (dropFrames == 0) {
            return std::nullopt;
        }
        const int64_t framesPerMin = nominal * 60 - dropFrames;
        const int64_t framesPer10Min = nominal * 60 * 10 - 9 * dropFrames;
        const int64_t d = totalFrames / framesPer10Min;
        const int64_t m = totalFrames % framesPer10Min;
        adjustedFrames = totalFrames + 9 * dropFrames * d;
        if (m >= dropFrames) {
            adjustedFrames += dropFrames * ((m - dropFrames) / framesPerMin);
        }
        frameSep = ';';
    }

    const int64_t ff = adjustedFrames % nominal;
    const int64_t totalSec = adjustedFrames / nominal;
    const int64_t ss = totalSec % 60;
    const int64_t totalMin = totalSec / 60;
    const int64_t mm = totalMin % 60;
    const int64_t hh = totalMin / 60;

    std::ostringstream oss;
    oss << std::setfill('0')
        << std::setw(2) << hh << ':'
        << std::setw(2) << mm << ':'
        << std::setw(2) << ss << frameSep
        << std::setw(2) << ff;
    return oss.str();
}

std::optional<RationalTime> parseSmpteTimecode(
    std::string_view text,
    const RationalRate &frameRate
) {
    if (!frameRate.isPositive()) {
        return std::nullopt;
    }
    const std::string input(text);
    static const std::regex pattern(R"(^(\d{2,}):([0-5]\d):([0-5]\d)([:;])(\d{2})$)");
    std::smatch match;
    if (!std::regex_match(input, match, pattern) || match[1].str().size() > 6) {
        return std::nullopt;
    }

    const int64_t hours = std::stoll(match[1].str());
    const int64_t minutes = std::stoll(match[2].str());
    const int64_t seconds = std::stoll(match[3].str());
    const bool dropFrame = (match[4].str() == ";");
    const int64_t frame = std::stoll(match[5].str());

    const int64_t nominal = nominalFps(frameRate);
    if (nominal <= 0 || frame >= nominal) {
        return std::nullopt;
    }

    int64_t totalFrames = (hours * 3600 + minutes * 60 + seconds) * nominal + frame;

    if (dropFrame) {
        const int64_t dropFrames = dropFramesForRate(frameRate);
        if (dropFrames == 0) {
            return std::nullopt;
        }
        // Reject SMPTE dropped frame labels (e.g. 00:01:00;00 and ;01 at 29.97).
        if ((minutes % 10 != 0) && seconds == 0 && frame < dropFrames) {
            return std::nullopt;
        }
        const int64_t totalMinutes = hours * 60 + minutes;
        const int64_t dropped = dropFrames * (totalMinutes - (totalMinutes / 10));
        totalFrames -= dropped;
    }

    return RationalTime::fromFrames(totalFrames, frameRate);
}

}  // namespace studioflow::time
