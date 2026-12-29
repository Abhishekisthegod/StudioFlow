#include "media/MediaCache.h"
#include "media/WaveformFormat.h"

#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <cstdint>
#include <cstring>

using namespace studioflow::media;

namespace {

WaveformData makeSampleWaveform() {
    WaveformData w;
    w.sampleRate = 48000;
    w.channels = 2;
    w.totalFrames = 256;

    WaveformLevel l0;
    l0.samplesPerBucket = 64;
    l0.bucketCount = 4;
    l0.peaks = {
        {-1000, 1200}, {-900, 950},
        {-2000, 2100}, {-1800, 1900},
        {-500, 600}, {-400, 450},
        {0, 0}, {0, 0},
    };
    WaveformLevel l1;
    l1.samplesPerBucket = 256;
    l1.bucketCount = 1;
    l1.peaks = {{-2000, 2100}, {-1800, 1900}};

    w.levels = {l0, l1};
    return w;
}

}  // namespace

class TestMediaCache : public QObject {
    Q_OBJECT

private slots:
    void crc32StandardVector() {
        const char *input = "123456789";
        const uint32_t crc = computeCrc32(reinterpret_cast<const uint8_t *>(input), std::strlen(input));
        QCOMPARE(crc, uint32_t{0xCBF43926U});
    }

    void sfpkRoundTripAndCorruptionChecks() {
        const WaveformData original = makeSampleWaveform();
        const auto encoded = encodeWaveformSfpk(original);
        QVERIFY2(encoded.ok(), encoded.ok() ? "" : encoded.error->message.c_str());

        // Exact expected size: 32 header + 2*24 level table + (4*2 + 1*2)*4 payload + 4 CRC = 124 bytes.
        QCOMPARE(encoded.value->size(), qsizetype{124});

        const auto decoded = decodeWaveformSfpk(*encoded.value);
        QVERIFY2(decoded.ok(), decoded.ok() ? "" : decoded.error->message.c_str());
        QCOMPARE(decoded.value->sampleRate, original.sampleRate);
        QCOMPARE(decoded.value->channels, original.channels);
        QCOMPARE(decoded.value->totalFrames, original.totalFrames);
        QCOMPARE(decoded.value->levels.size(), size_t{2});
        QCOMPARE(decoded.value->levels[0].peaks[2], (PeakSample{-2000, 2100}));

        // Truncated rejected.
        QByteArray trunc = *encoded.value;
        trunc.chop(10);
        const auto truncRes = decodeWaveformSfpk(trunc);
        QVERIFY(!truncRes.ok());
        QCOMPARE(truncRes.error->code, ErrorCode::CorruptMedia);

        // Single bit flip caught by CRC-32.
        QByteArray flipped = *encoded.value;
        flipped[40] = static_cast<char>(flipped[40] ^ 0x01);
        const auto flipRes = decodeWaveformSfpk(flipped);
        QVERIFY(!flipRes.ok());
        QCOMPARE(flipRes.error->code, ErrorCode::CorruptMedia);

        // Bad magic rejected.
        QByteArray badMagic = *encoded.value;
        badMagic[0] = 'X';
        QCOMPARE(decodeWaveformSfpk(badMagic).error->code, ErrorCode::CorruptMedia);

        // Unsupported version rejected with UnsupportedVersion.
        QByteArray badVer = *encoded.value;
        badVer[4] = 99;
        const auto verRes = decodeWaveformSfpk(badVer);
        QVERIFY(!verRes.ok());
        QCOMPARE(verRes.error->code, ErrorCode::UnsupportedVersion);

        // Non-monotonic samplesPerBucket rejected.
        WaveformData badOrder = original;
        badOrder.levels[1].samplesPerBucket = 64;
        QVERIFY(!encodeWaveformSfpk(badOrder).ok());

        // Atomic write & reload.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString sfpkPath = QDir(dir.path()).filePath(QStringLiteral("wave.sfpk"));
        const auto written = writeWaveformSfpkAtomic(sfpkPath, original);
        QVERIFY(written.ok());
        const auto reloaded = readWaveformSfpkFile(sfpkPath);
        QVERIFY(reloaded.ok());
        QCOMPARE(reloaded.value->levels[1].peaks[1], (PeakSample{-1800, 1900}));
    }

    void cacheKeyInvalidationAndLruEviction() {
        CacheKeyParams p1{"sha-aaa", 1000, 100, 1, "waveform", "stream=0;spb=64,512"};
        CacheKeyParams p2 = p1;
        p2.generatorVersion = 2;
        CacheKeyParams p3 = p1;
        p3.variantParams = "stream=0;spb=128,512";

        const std::string k1 = makeCacheKey(p1);
        QVERIFY(k1 != makeCacheKey(p2));
        QVERIFY(k1 != makeCacheKey(p3));
        QCOMPARE(k1, makeCacheKey(p1));

        // Memory LRU respects budget and pinning.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        MediaCache cache(MediaCacheConfig{dir.path(), 10, 12});

        cache.putMemory("a", QByteArray(5, 'a'));
        cache.putMemory("b", QByteArray(5, 'b'));
        cache.pin("a");
        cache.putMemory("c", QByteArray(5, 'c'));  // Must evict "b", NOT pinned "a"!
        QVERIFY(cache.getMemory("a").has_value());
        QVERIFY(!cache.getMemory("b").has_value());
        QVERIFY(cache.getMemory("c").has_value());
        cache.unpin("a");

        // Disk LRU eviction & index persistence.
        QVERIFY(cache.putDiskAtomic("thumbs", "d1", "raw", QByteArray(5, '1')).ok());
        QVERIFY(cache.putDiskAtomic("thumbs", "d2", "raw", QByteArray(5, '2')).ok());
        // Touch d1 so d2 becomes least-recently used.
        QVERIFY(cache.getDisk("d1").has_value());
        QVERIFY(cache.putDiskAtomic("thumbs", "d3", "raw", QByteArray(5, '3')).ok());
        QVERIFY(cache.getDisk("d1").has_value());
        QVERIFY(!cache.getDisk("d2").has_value());
        QVERIFY(cache.getDisk("d3").has_value());

        QVERIFY(cache.saveIndex().ok());
        MediaCache reloaded(MediaCacheConfig{dir.path(), 10, 12});
        QVERIFY(reloaded.loadIndex().ok());
        QCOMPARE(reloaded.diskBytesUsed(), uint64_t{10});
        QVERIFY(reloaded.getDisk("d1").has_value());
    }
};

QTEST_MAIN(TestMediaCache)
#include "test_media_cache.moc"
