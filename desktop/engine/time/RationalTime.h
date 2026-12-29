#pragma once

#include <compare>
#include <cstdint>
#include <optional>
#include <string>

namespace studioflow::time {

// Canonical internal tick base (Flicks): exact integer ticks per second for
// 24, 25, 30, 50, 60, 120, 24000/1001, 30000/1001, 60000/1001 fps and
// 44100, 48000, 96000, 192000 Hz audio sample rates.
inline constexpr int64_t kTicksPerSecond = 705'600'000LL;

enum class RoundingMode {
    Truncate,  // Toward zero
    Floor,     // Toward -infinity
    Ceil,      // Toward +infinity
    Nearest,   // Round half away from zero
};

// Overflow-safe exact rescale computing (value * numerator) / denominator in 128-bit precision.
// Returns std::nullopt on denominator == 0 or if the rounded result does not fit in int64_t.
std::optional<int64_t> mulDiv128(
    int64_t value,
    int64_t numerator,
    int64_t denominator,
    RoundingMode mode = RoundingMode::Nearest
);

// Exact rational rate (e.g. 24000/1001 fps, speed ratio 1/1).
struct RationalRate {
    int64_t num = 24;
    int64_t den = 1;

    constexpr bool isValid() const noexcept { return den > 0; }
    constexpr bool isPositive() const noexcept { return num > 0 && den > 0; }
    constexpr bool isZero() const noexcept { return num == 0 && den > 0; }

    RationalRate reduced() const noexcept;
    double toDouble() const noexcept;

    static std::strong_ordering compare(const RationalRate &lhs, const RationalRate &rhs) noexcept;
};

bool operator==(const RationalRate &lhs, const RationalRate &rhs) noexcept;
std::strong_ordering operator<=>(const RationalRate &lhs, const RationalRate &rhs) noexcept;

// Exact rational timestamp or duration: value / timescale seconds.
struct RationalTime {
    int64_t value = 0;
    int64_t timescale = 1;

    constexpr bool isValid() const noexcept { return timescale > 0; }
    constexpr bool isZero() const noexcept { return timescale > 0 && value == 0; }
    constexpr bool isNegative() const noexcept { return timescale > 0 && value < 0; }
    constexpr bool isPositive() const noexcept { return timescale > 0 && value > 0; }

    static constexpr RationalTime zero(int64_t scale = 1) noexcept {
        return RationalTime{0, scale > 0 ? scale : 1};
    }

    static RationalTime fromFrames(int64_t frameIndex, const RationalRate &frameRate);
    static RationalTime fromSamples(int64_t sampleIndex, int64_t sampleRate);
    static constexpr RationalTime fromFlicks(int64_t ticks) noexcept {
        return RationalTime{ticks, kTicksPerSecond};
    }

    RationalTime reduced() const noexcept;
    std::optional<RationalTime> rescaledTo(
        int64_t targetTimescale,
        RoundingMode mode = RoundingMode::Nearest
    ) const noexcept;

    std::optional<int64_t> toFlicks(RoundingMode mode = RoundingMode::Nearest) const noexcept;
    std::optional<int64_t> toFrames(
        const RationalRate &frameRate,
        RoundingMode mode = RoundingMode::Floor
    ) const noexcept;
    std::optional<int64_t> toSamples(
        int64_t sampleRate,
        RoundingMode mode = RoundingMode::Nearest
    ) const noexcept;

    double toSeconds() const noexcept;
    std::string toString() const;

    static std::optional<RationalTime> add(const RationalTime &lhs, const RationalTime &rhs) noexcept;
    static std::optional<RationalTime> sub(const RationalTime &lhs, const RationalTime &rhs) noexcept;
    static std::optional<RationalTime> negate(const RationalTime &t) noexcept;

    // Multiply/divide duration by a positive or signed RationalRate (e.g. speed_ratio).
    static std::optional<RationalTime> scale(
        const RationalTime &t,
        const RationalRate &factor,
        RoundingMode mode = RoundingMode::Nearest
    ) noexcept;

    static std::strong_ordering compare(const RationalTime &lhs, const RationalTime &rhs) noexcept;
};

bool operator==(const RationalTime &lhs, const RationalTime &rhs) noexcept;
std::strong_ordering operator<=>(const RationalTime &lhs, const RationalTime &rhs) noexcept;

// Half-open interval [start, start + duration).
struct TimeRange {
    RationalTime start;
    RationalTime duration;

    bool isValid() const noexcept;
    std::optional<RationalTime> end() const noexcept;
    bool contains(const RationalTime &t) const noexcept;
    bool overlaps(const TimeRange &other) const noexcept;
};

}  // namespace studioflow::time
