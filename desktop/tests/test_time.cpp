#include "time/RationalTime.h"
#include "time/Timecode.h"

#include <QtTest/QtTest>

#include <cstdint>
#include <limits>

using studioflow::time::kTicksPerSecond;
using studioflow::time::mulDiv128;
using studioflow::time::RationalRate;
using studioflow::time::RationalTime;
using studioflow::time::RoundingMode;
using studioflow::time::TimeRange;
using studioflow::time::TimecodeFormat;

class TestTime : public QObject {
    Q_OBJECT

private slots:
    void flicksExactnessForStandardRates() {
        const struct Case {
            RationalRate rate;
            int64_t expectedTicks;
        } frameCases[] = {
            {{24, 1}, 29'400'000LL},
            {{24000, 1001}, 29'429'400LL},
            {{25, 1}, 28'224'000LL},
            {{30, 1}, 23'520'000LL},
            {{30000, 1001}, 23'543'520LL},
            {{50, 1}, 14'112'000LL},
            {{60, 1}, 11'760'000LL},
            {{60000, 1001}, 11'771'760LL},
            {{120, 1}, 5'880'000LL},
        };

        for (const auto &c : frameCases) {
            const RationalTime oneFrame = RationalTime::fromFrames(1, c.rate);
            const auto ticks = oneFrame.toFlicks();
            QVERIFY(ticks.has_value());
            QCOMPARE(*ticks, c.expectedTicks);

            // Round-trip frame index without drift even far into a 10-hour timeline.
            const int64_t frameIndex = 1'000'000LL;
            const RationalTime t = RationalTime::fromFrames(frameIndex, c.rate);
            const auto back = t.toFrames(c.rate, RoundingMode::Nearest);
            QVERIFY(back.has_value());
            QCOMPARE(*back, frameIndex);
        }

        QCOMPARE(*RationalTime::fromSamples(1, 44100).toFlicks(), int64_t{16'000});
        QCOMPARE(*RationalTime::fromSamples(1, 48000).toFlicks(), int64_t{14'700});
        QCOMPARE(*RationalTime::fromSamples(1, 96000).toFlicks(), int64_t{7'350});
        QCOMPARE(*RationalTime::fromSamples(1, 192000).toFlicks(), int64_t{3'675});
        QCOMPARE(kTicksPerSecond, int64_t{705'600'000});
    }

    void mulDiv128SafetyAndRounding() {
        // Divide by zero returns nullopt.
        QVERIFY(!mulDiv128(10, 2, 0).has_value());

        // Large intermediate product that would overflow 64-bit still computes accurately.
        const int64_t big = 1'000'000'000'000LL;
        const auto exact = mulDiv128(big, 1'000'000'000LL, 1'000'000'000LL);
        QVERIFY(exact.has_value());
        QCOMPARE(*exact, big);

        // Overflow beyond int64_t returns nullopt.
        const auto overflow = mulDiv128(std::numeric_limits<int64_t>::max(), 2, 1);
        QVERIFY(!overflow.has_value());

        // INT64_MIN edge case: (-INT64_MIN) overflows positive int64_t, identity succeeds.
        const auto idMin = mulDiv128(std::numeric_limits<int64_t>::min(), 1, 1);
        QVERIFY(idMin.has_value());
        QCOMPARE(*idMin, std::numeric_limits<int64_t>::min());
        QVERIFY(!mulDiv128(std::numeric_limits<int64_t>::min(), -1, 1).has_value());

        // Rounding modes on 5/2 = 2.5 and -5/2 = -2.5.
        QCOMPARE(*mulDiv128(5, 1, 2, RoundingMode::Truncate), int64_t{2});
        QCOMPARE(*mulDiv128(5, 1, 2, RoundingMode::Floor), int64_t{2});
        QCOMPARE(*mulDiv128(5, 1, 2, RoundingMode::Ceil), int64_t{3});
        QCOMPARE(*mulDiv128(5, 1, 2, RoundingMode::Nearest), int64_t{3});

        QCOMPARE(*mulDiv128(-5, 1, 2, RoundingMode::Truncate), int64_t{-2});
        QCOMPARE(*mulDiv128(-5, 1, 2, RoundingMode::Floor), int64_t{-3});
        QCOMPARE(*mulDiv128(-5, 1, 2, RoundingMode::Ceil), int64_t{-2});
        QCOMPARE(*mulDiv128(-5, 1, 2, RoundingMode::Nearest), int64_t{-3});
    }

    void arithmeticAndComparisonAcrossTimescales() {
        // 1001/24000 == 2002/48000 exactly.
        const RationalTime a{1001, 24000};
        const RationalTime b{2002, 48000};
        QVERIFY(a == b);

        // Zero-drift accumulation over 100,000 NTSC 29.97 frames.
        const RationalRate ntsc{30000, 1001};
        RationalTime sum = RationalTime::zero(30000);
        const RationalTime step = RationalTime::fromFrames(1, ntsc);
        for (int i = 0; i < 100000; ++i) {
            const auto next = RationalTime::add(sum, step);
            QVERIFY(next.has_value());
            sum = *next;
        }
        QCOMPARE(sum, RationalTime::fromFrames(100000, ntsc));

        // 128-bit comparison avoids 64-bit cross-multiplication overflow.
        const int64_t largeScale = 1'000'000'000'000LL;
        const RationalTime hi{largeScale + 1, largeScale};
        const RationalTime lo{largeScale, largeScale - 1};
        QVERIFY(hi < lo);  // 1 + 1e-12 < 1 + 1/(1e12-1)
    }

    void timeRangeSemantics() {
        const TimeRange r1{RationalTime{10, 24}, RationalTime{20, 24}};
        const TimeRange r2{RationalTime{30, 24}, RationalTime{10, 24}};  // Adjacent, no overlap.
        const TimeRange r3{RationalTime{29, 24}, RationalTime{5, 24}};   // Overlaps by 1 frame.

        QVERIFY(r1.isValid());
        QVERIFY(r1.contains(RationalTime{10, 24}));
        QVERIFY(r1.contains(RationalTime{29, 24}));
        QVERIFY(!r1.contains(RationalTime{30, 24}));  // Half-open end excluded.
        QVERIFY(!r1.overlaps(r2));
        QVERIFY(r1.overlaps(r3));
    }

    void smpteDropFrameAndNonDropFrame() {
        const RationalRate ntsc2997{30000, 1001};
        QVERIFY(studioflow::time::supportsDropFrame(ntsc2997));
        QVERIFY(!studioflow::time::supportsDropFrame({24, 1}));

        // Critical SMPTE 12M drop-frame boundaries at 29.97 fps:
        QCOMPARE(
            *studioflow::time::formatTimecode(
                RationalTime::fromFrames(1799, ntsc2997), ntsc2997, TimecodeFormat::DropFrame
            ),
            std::string("00:00:59;29")
        );
        QCOMPARE(
            *studioflow::time::formatTimecode(
                RationalTime::fromFrames(1800, ntsc2997), ntsc2997, TimecodeFormat::DropFrame
            ),
            std::string("00:01:00;02")
        );
        QCOMPARE(
            *studioflow::time::formatTimecode(
                RationalTime::fromFrames(17981, ntsc2997), ntsc2997, TimecodeFormat::DropFrame
            ),
            std::string("00:09:59;29")
        );
        QCOMPARE(
            *studioflow::time::formatTimecode(
                RationalTime::fromFrames(17982, ntsc2997), ntsc2997, TimecodeFormat::DropFrame
            ),
            std::string("00:10:00;00")
        );

        // Parse back matches exact frame indices.
        QCOMPARE(
            *studioflow::time::parseSmpteTimecode("00:01:00;02", ntsc2997),
            RationalTime::fromFrames(1800, ntsc2997)
        );
        QCOMPARE(
            *studioflow::time::parseSmpteTimecode("00:10:00;00", ntsc2997),
            RationalTime::fromFrames(17982, ntsc2997)
        );
        // Invalid dropped frame label must be rejected.
        QVERIFY(!studioflow::time::parseSmpteTimecode("00:01:00;00", ntsc2997).has_value());
        QVERIFY(!studioflow::time::parseSmpteTimecode("00:01:00;01", ntsc2997).has_value());

        // Non-drop-frame at 24 fps.
        const RationalRate fps24{24, 1};
        QCOMPARE(
            *studioflow::time::formatTimecode(
                RationalTime::fromFrames(86400, fps24), fps24, TimecodeFormat::NonDropFrame
            ),
            std::string("01:00:00:00")
        );
        QCOMPARE(
            *studioflow::time::parseSmpteTimecode("01:00:00:00", fps24),
            RationalTime::fromFrames(86400, fps24)
        );

        // Milliseconds and samples formatting.
        QCOMPARE(
            *studioflow::time::formatTimecode(
                RationalTime{1500, 1000}, fps24, TimecodeFormat::Milliseconds
            ),
            std::string("00:00:01.500")
        );
        QCOMPARE(
            *studioflow::time::formatTimecode(
                RationalTime{1, 2}, fps24, TimecodeFormat::Samples, 48000
            ),
            std::string("24000")
        );
    }

    void speedRatioPrecisionAndRounding() {
        // RationalTime::scale preserves the input timescale and rounds with the requested mode
        // (Nearest = half away from zero by default).

        // Exact cases stay lossless.
        QCOMPARE(
            *RationalTime::scale(RationalTime{48, 24}, RationalRate{1, 2}, RoundingMode::Nearest),
            (RationalTime{24, 24})
        );
        QCOMPARE(
            *RationalTime::scale(RationalTime{47, 24}, RationalRate{2, 1}, RoundingMode::Nearest),
            (RationalTime{94, 24})
        );

        // Odd duration at 2x speed (factor 1/2): 47/24 * 1/2 = 23.5/24 -> rounds to 24/24 under Nearest
        // and 23/24 under Floor/Truncate (timescale remains 24 rather than widening to 48).
        const auto oddHalfNearest =
            RationalTime::scale(RationalTime{47, 24}, RationalRate{1, 2}, RoundingMode::Nearest);
        QVERIFY(oddHalfNearest.has_value());
        QCOMPARE(oddHalfNearest->timescale, int64_t{24});
        QCOMPARE(oddHalfNearest->value, int64_t{24});

        const auto oddHalfFloor =
            RationalTime::scale(RationalTime{47, 24}, RationalRate{1, 2}, RoundingMode::Floor);
        QVERIFY(oddHalfFloor.has_value());
        QCOMPARE(oddHalfFloor->value, int64_t{23});

        // Fractional factor 2/3 (inverse of 3/2 speed) on 5/24 -> 10/3 = 3.333... -> 3/24 (Nearest), 4/24 (Ceil).
        const auto fracNearest =
            RationalTime::scale(RationalTime{5, 24}, RationalRate{2, 3}, RoundingMode::Nearest);
        QVERIFY(fracNearest.has_value());
        QCOMPARE(fracNearest->timescale, int64_t{24});
        QCOMPARE(fracNearest->value, int64_t{3});

        const auto fracCeil =
            RationalTime::scale(RationalTime{5, 24}, RationalRate{2, 3}, RoundingMode::Ceil);
        QVERIFY(fracCeil.has_value());
        QCOMPARE(fracCeil->value, int64_t{4});

        // Fractional factor on Flicks base preserves higher precision than frame timescale.
        const auto flicksDur = RationalTime{47, 24}.rescaledTo(kTicksPerSecond);
        QVERIFY(flicksDur.has_value());
        const auto flicksHalf = RationalTime::scale(*flicksDur, RationalRate{1, 2}, RoundingMode::Nearest);
        QVERIFY(flicksHalf.has_value());
        QCOMPARE(flicksHalf->timescale, kTicksPerSecond);
        // 47 * 29,400,000 / 2 = 690,900,000 ticks exactly.
        QCOMPARE(flicksHalf->value, int64_t{690'900'000});

        // Zero denominator returns nullopt.
        QVERIFY(!RationalTime::scale(RationalTime{10, 24}, RationalRate{1, 0}).has_value());
    }
};

QTEST_MAIN(TestTime)
#include "test_time.moc"
