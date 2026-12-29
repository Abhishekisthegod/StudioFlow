#include "time/RationalTime.h"

#include <limits>
#include <numeric>
#include <sstream>
#include <utility>

#if defined(_MSC_VER) && defined(_M_X64)
#include <intrin.h>
#endif

namespace studioflow::time {

namespace {

struct UInt128 {
    uint64_t hi = 0;
    uint64_t lo = 0;

    friend std::strong_ordering operator<=>(const UInt128 &lhs, const UInt128 &rhs) noexcept {
        if (lhs.hi != rhs.hi) {
            return lhs.hi <=> rhs.hi;
        }
        return lhs.lo <=> rhs.lo;
    }

    friend bool operator==(const UInt128 &lhs, const UInt128 &rhs) noexcept {
        return lhs.hi == rhs.hi && lhs.lo == rhs.lo;
    }
};

constexpr uint64_t absToU64(int64_t v) noexcept {
    if (v < 0) {
        return uint64_t{0} - static_cast<uint64_t>(v);
    }
    return static_cast<uint64_t>(v);
}

UInt128 mulU64(uint64_t a, uint64_t b) noexcept {
#if defined(_MSC_VER) && defined(_M_X64)
    uint64_t hi = 0;
    const uint64_t lo = _umul128(a, b, &hi);
    return UInt128{hi, lo};
#elif defined(__SIZEOF_INT128__)
    const unsigned __int128 prod = static_cast<unsigned __int128>(a) * static_cast<unsigned __int128>(b);
    return UInt128{static_cast<uint64_t>(prod >> 64), static_cast<uint64_t>(prod)};
#else
    // Portable 32x32-bit partial products.
    const uint64_t aLo = a & 0xFFFFFFFFULL;
    const uint64_t aHi = a >> 32;
    const uint64_t bLo = b & 0xFFFFFFFFULL;
    const uint64_t bHi = b >> 32;

    const uint64_t p0 = aLo * bLo;
    const uint64_t p1 = aLo * bHi;
    const uint64_t p2 = aHi * bLo;
    const uint64_t p3 = aHi * bHi;

    const uint64_t mid = (p0 >> 32) + (p1 & 0xFFFFFFFFULL) + (p2 & 0xFFFFFFFFULL);
    const uint64_t lo = (p0 & 0xFFFFFFFFULL) | (mid << 32);
    const uint64_t hi = p3 + (p1 >> 32) + (p2 >> 32) + (mid >> 32);
    return UInt128{hi, lo};
#endif
}

// Divides (hi, lo) by divisor where strictly hi < divisor (guaranteed no divide overflow).
std::pair<uint64_t, uint64_t> divMod128By64(uint64_t hi, uint64_t lo, uint64_t divisor) noexcept {
#if defined(_MSC_VER) && defined(_M_X64)
    uint64_t rem = 0;
    const uint64_t q = _udiv128(hi, lo, divisor, &rem);
    return {q, rem};
#elif defined(__SIZEOF_INT128__)
    const unsigned __int128 combined =
        (static_cast<unsigned __int128>(hi) << 64) | static_cast<unsigned __int128>(lo);
    return {static_cast<uint64_t>(combined / divisor), static_cast<uint64_t>(combined % divisor)};
#else
    uint64_t rem = hi;
    uint64_t q = 0;
    for (int bit = 63; bit >= 0; --bit) {
        const uint64_t topBit = rem >> 63;
        rem = (rem << 1) | ((lo >> bit) & 1ULL);
        if (topBit != 0 || rem >= divisor) {
            rem -= divisor;
            q |= (uint64_t{1} << bit);
        }
    }
    return {q, rem};
#endif
}

std::strong_ordering compareSignedRatios(
    int64_t numA,
    uint64_t denA,
    int64_t numB,
    uint64_t denB
) noexcept {
    const bool negA = numA < 0;
    const bool negB = numB < 0;
    if (negA != negB) {
        return negA ? std::strong_ordering::less : std::strong_ordering::greater;
    }
    if (numA == 0 && numB == 0) {
        return std::strong_ordering::equal;
    }
    const UInt128 lhs = mulU64(absToU64(numA), denB);
    const UInt128 rhs = mulU64(absToU64(numB), denA);
    if (lhs == rhs) {
        return std::strong_ordering::equal;
    }
    if (negA) {
        return (lhs > rhs) ? std::strong_ordering::less : std::strong_ordering::greater;
    }
    return (lhs < rhs) ? std::strong_ordering::less : std::strong_ordering::greater;
}

bool checkedMulPosI64(int64_t a, int64_t b, int64_t &out) noexcept {
    if (a <= 0 || b <= 0) {
        return false;
    }
    if (a > std::numeric_limits<int64_t>::max() / b) {
        return false;
    }
    out = a * b;
    return true;
}

bool checkedAddI64(int64_t a, int64_t b, int64_t &out) noexcept {
    if (b > 0 && a > std::numeric_limits<int64_t>::max() - b) {
        return false;
    }
    if (b < 0 && a < std::numeric_limits<int64_t>::min() - b) {
        return false;
    }
    out = a + b;
    return true;
}

}  // namespace

std::optional<int64_t> mulDiv128(
    int64_t value,
    int64_t numerator,
    int64_t denominator,
    RoundingMode mode
) {
    if (denominator == 0) {
        return std::nullopt;
    }
    if (value == 0 || numerator == 0) {
        return int64_t{0};
    }

    const bool negative = ((value < 0) != (numerator < 0)) != (denominator < 0);
    const uint64_t a = absToU64(value);
    const uint64_t b = absToU64(numerator);
    const uint64_t d = absToU64(denominator);

    const UInt128 prod = mulU64(a, b);
    // Reduce high word first so the 128-by-64 division can never overflow.
    const uint64_t qHi = prod.hi / d;
    if (qHi != 0) {
        return std::nullopt;
    }
    const uint64_t rHi = prod.hi % d;
    auto [q, rem] = divMod128By64(rHi, prod.lo, d);

    bool roundUp = false;
    if (rem != 0) {
        switch (mode) {
        case RoundingMode::Truncate:
            roundUp = false;
            break;
        case RoundingMode::Floor:
            roundUp = negative;
            break;
        case RoundingMode::Ceil:
            roundUp = !negative;
            break;
        case RoundingMode::Nearest:
            // Equivalent to (2 * rem >= d) without risking uint64_t overflow.
            roundUp = (rem >= (d - rem));
            break;
        }
    }

    if (roundUp) {
        if (q == std::numeric_limits<uint64_t>::max()) {
            return std::nullopt;
        }
        ++q;
    }

    constexpr uint64_t kMaxPos = static_cast<uint64_t>(std::numeric_limits<int64_t>::max());
    constexpr uint64_t kMaxNegMag = uint64_t{1} << 63;

    if (!negative) {
        if (q > kMaxPos) {
            return std::nullopt;
        }
        return static_cast<int64_t>(q);
    }

    if (q > kMaxNegMag) {
        return std::nullopt;
    }
    if (q == kMaxNegMag) {
        return std::numeric_limits<int64_t>::min();
    }
    return -static_cast<int64_t>(q);
}

RationalRate RationalRate::reduced() const noexcept {
    if (!isValid()) {
        return *this;
    }
    if (num == 0) {
        return RationalRate{0, 1};
    }
    const uint64_t g = std::gcd(absToU64(num), static_cast<uint64_t>(den));
    if (g <= 1) {
        return *this;
    }
    const int64_t newDen = static_cast<int64_t>(static_cast<uint64_t>(den) / g);
    const uint64_t newNumMag = absToU64(num) / g;
    const int64_t newNum = (num < 0) ? -static_cast<int64_t>(newNumMag) : static_cast<int64_t>(newNumMag);
    return RationalRate{newNum, newDen};
}

double RationalRate::toDouble() const noexcept {
    if (!isValid()) {
        return 0.0;
    }
    return static_cast<double>(num) / static_cast<double>(den);
}

std::strong_ordering RationalRate::compare(const RationalRate &lhs, const RationalRate &rhs) noexcept {
    if (!lhs.isValid() || !rhs.isValid()) {
        return lhs.den <=> rhs.den;
    }
    return compareSignedRatios(
        lhs.num,
        static_cast<uint64_t>(lhs.den),
        rhs.num,
        static_cast<uint64_t>(rhs.den)
    );
}

bool operator==(const RationalRate &lhs, const RationalRate &rhs) noexcept {
    if (!lhs.isValid() || !rhs.isValid()) {
        return lhs.num == rhs.num && lhs.den == rhs.den;
    }
    return RationalRate::compare(lhs, rhs) == std::strong_ordering::equal;
}

std::strong_ordering operator<=>(const RationalRate &lhs, const RationalRate &rhs) noexcept {
    return RationalRate::compare(lhs, rhs);
}

RationalTime RationalTime::fromFrames(int64_t frameIndex, const RationalRate &frameRate) {
    if (!frameRate.isPositive()) {
        return RationalTime{0, 0};  // Invalid sentinel
    }
    const auto val = mulDiv128(frameIndex, frameRate.den, 1, RoundingMode::Truncate);
    if (!val.has_value()) {
        return RationalTime{0, 0};
    }
    return RationalTime{*val, frameRate.num};
}

RationalTime RationalTime::fromSamples(int64_t sampleIndex, int64_t sampleRate) {
    if (sampleRate <= 0) {
        return RationalTime{0, 0};
    }
    return RationalTime{sampleIndex, sampleRate};
}

RationalTime RationalTime::reduced() const noexcept {
    if (!isValid()) {
        return *this;
    }
    if (value == 0) {
        return RationalTime{0, 1};
    }
    const uint64_t g = std::gcd(absToU64(value), static_cast<uint64_t>(timescale));
    if (g <= 1) {
        return *this;
    }
    const int64_t newScale = static_cast<int64_t>(static_cast<uint64_t>(timescale) / g);
    const uint64_t newMag = absToU64(value) / g;
    const int64_t newVal = (value < 0) ? -static_cast<int64_t>(newMag) : static_cast<int64_t>(newMag);
    return RationalTime{newVal, newScale};
}

std::optional<RationalTime> RationalTime::rescaledTo(
    int64_t targetTimescale,
    RoundingMode mode
) const noexcept {
    if (!isValid() || targetTimescale <= 0) {
        return std::nullopt;
    }
    if (timescale == targetTimescale) {
        return *this;
    }
    const auto rescaled = mulDiv128(value, targetTimescale, timescale, mode);
    if (!rescaled.has_value()) {
        return std::nullopt;
    }
    return RationalTime{*rescaled, targetTimescale};
}

std::optional<int64_t> RationalTime::toFlicks(RoundingMode mode) const noexcept {
    if (!isValid()) {
        return std::nullopt;
    }
    return mulDiv128(value, kTicksPerSecond, timescale, mode);
}

std::optional<int64_t> RationalTime::toFrames(
    const RationalRate &frameRate,
    RoundingMode mode
) const noexcept {
    if (!isValid() || !frameRate.isPositive()) {
        return std::nullopt;
    }
    // Compute exact single-step quotient to avoid double rounding or premature overflow.
    int64_t combinedDen = 0;
    if (checkedMulPosI64(timescale, frameRate.den, combinedDen)) {
        return mulDiv128(value, frameRate.num, combinedDen, mode);
    }
    const RationalRate reducedRate = frameRate.reduced();
    if (checkedMulPosI64(timescale, reducedRate.den, combinedDen)) {
        return mulDiv128(value, reducedRate.num, combinedDen, mode);
    }
    return std::nullopt;
}

std::optional<int64_t> RationalTime::toSamples(
    int64_t sampleRate,
    RoundingMode mode
) const noexcept {
    if (!isValid() || sampleRate <= 0) {
        return std::nullopt;
    }
    return mulDiv128(value, sampleRate, timescale, mode);
}

double RationalTime::toSeconds() const noexcept {
    if (!isValid()) {
        return 0.0;
    }
    return static_cast<double>(value) / static_cast<double>(timescale);
}

std::string RationalTime::toString() const {
    std::ostringstream oss;
    oss << value << '/' << timescale;
    return oss.str();
}

std::optional<RationalTime> RationalTime::add(const RationalTime &lhs, const RationalTime &rhs) noexcept {
    if (!lhs.isValid() || !rhs.isValid()) {
        return std::nullopt;
    }
    if (lhs.timescale == rhs.timescale) {
        int64_t sum = 0;
        if (!checkedAddI64(lhs.value, rhs.value, sum)) {
            return std::nullopt;
        }
        return RationalTime{sum, lhs.timescale};
    }

    const int64_t g = std::gcd(lhs.timescale, rhs.timescale);
    const int64_t rhsFactor = lhs.timescale / g;
    const int64_t lhsFactor = rhs.timescale / g;

    int64_t commonScale = 0;
    if (!checkedMulPosI64(lhs.timescale, lhsFactor, commonScale)) {
        return std::nullopt;
    }
    const auto aVal = mulDiv128(lhs.value, lhsFactor, 1, RoundingMode::Truncate);
    const auto bVal = mulDiv128(rhs.value, rhsFactor, 1, RoundingMode::Truncate);
    if (!aVal.has_value() || !bVal.has_value()) {
        return std::nullopt;
    }
    int64_t sum = 0;
    if (!checkedAddI64(*aVal, *bVal, sum)) {
        return std::nullopt;
    }
    return RationalTime{sum, commonScale};
}

std::optional<RationalTime> RationalTime::sub(const RationalTime &lhs, const RationalTime &rhs) noexcept {
    const auto neg = negate(rhs);
    if (!neg.has_value()) {
        return std::nullopt;
    }
    return add(lhs, *neg);
}

std::optional<RationalTime> RationalTime::negate(const RationalTime &t) noexcept {
    if (!t.isValid() || t.value == std::numeric_limits<int64_t>::min()) {
        return std::nullopt;
    }
    return RationalTime{-t.value, t.timescale};
}

std::optional<RationalTime> RationalTime::scale(
    const RationalTime &t,
    const RationalRate &factor,
    RoundingMode mode
) noexcept {
    if (!t.isValid() || !factor.isValid()) {
        return std::nullopt;
    }
    if (factor.num == 0 || t.value == 0) {
        return RationalTime::zero(t.timescale);
    }
    const auto scaled = mulDiv128(t.value, factor.num, factor.den, mode);
    if (!scaled.has_value()) {
        return std::nullopt;
    }
    return RationalTime{*scaled, t.timescale};
}

std::strong_ordering RationalTime::compare(const RationalTime &lhs, const RationalTime &rhs) noexcept {
    if (!lhs.isValid() || !rhs.isValid()) {
        return lhs.timescale <=> rhs.timescale;
    }
    if (lhs.timescale == rhs.timescale) {
        return lhs.value <=> rhs.value;
    }
    return compareSignedRatios(
        lhs.value,
        static_cast<uint64_t>(lhs.timescale),
        rhs.value,
        static_cast<uint64_t>(rhs.timescale)
    );
}

bool operator==(const RationalTime &lhs, const RationalTime &rhs) noexcept {
    if (!lhs.isValid() || !rhs.isValid()) {
        return lhs.value == rhs.value && lhs.timescale == rhs.timescale;
    }
    return RationalTime::compare(lhs, rhs) == std::strong_ordering::equal;
}

std::strong_ordering operator<=>(const RationalTime &lhs, const RationalTime &rhs) noexcept {
    return RationalTime::compare(lhs, rhs);
}

bool TimeRange::isValid() const noexcept {
    return start.isValid() && duration.isValid() && !duration.isNegative() && end().has_value();
}

std::optional<RationalTime> TimeRange::end() const noexcept {
    if (!start.isValid() || !duration.isValid()) {
        return std::nullopt;
    }
    return RationalTime::add(start, duration);
}

bool TimeRange::contains(const RationalTime &t) const noexcept {
    const auto endTime = end();
    if (!isValid() || !endTime.has_value() || !t.isValid()) {
        return false;
    }
    return t >= start && t < *endTime;
}

bool TimeRange::overlaps(const TimeRange &other) const noexcept {
    const auto aEnd = end();
    const auto bEnd = other.end();
    if (!isValid() || !other.isValid() || !aEnd.has_value() || !bEnd.has_value()) {
        return false;
    }
    if (duration.isZero() || other.duration.isZero()) {
        return false;
    }
    return start < *bEnd && other.start < *aEnd;
}

}  // namespace studioflow::time
