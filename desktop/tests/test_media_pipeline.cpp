#include "media/ImportPipeline.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include <vector>

using namespace studioflow::media;

namespace {

QString makeMp4File(const QTemporaryDir &dir, const QString &name, const QByteArray &tag = "1") {
    const QString path = QDir(dir.path()).filePath(name);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        return {};
    }
    QByteArray b("\x00\x00\x00\x18""ftypisom\x00\x00\x02\x00""isomiso2mp41", 24);
    b.append(tag);
    f.write(b);
    f.close();
    return path;
}

class MockProber final : public IMediaProber {
public:
    Result<MediaMetadata> probe(const std::string &, const CancelToken &cancel) override {
        if (cancel.isCancelled()) {
            return Result<MediaMetadata>::failure(ErrorCode::Cancelled, "Cancelled");
        }
        MediaMetadata m;
        m.container = ContainerKind::Mp4;
        m.containerName = "mp4";
        VideoStreamInfo v;
        v.streamIndex = 0;
        v.codec = "h264";
        v.width = 1920;
        v.height = 1080;
        m.videoStreams.push_back(v);
        AudioStreamInfo a;
        a.streamIndex = 1;
        a.codec = "aac";
        a.sampleRate = 48000;
        a.channels = 2;
        m.audioStreams.push_back(a);
        return Result<MediaMetadata>::success(std::move(m));
    }
};

class FailingThumbGen final : public IThumbnailGenerator {
public:
    Result<ImageBuffer> generate(const std::string &, std::optional<RationalTime>, int, const CancelToken &) override {
        return Result<ImageBuffer>::failure(ErrorCode::IoError, "Simulated thumb error");
    }
};

class BlockingWaveGen final : public IWaveformGenerator {
public:
    std::atomic<bool> entered{false};
    std::atomic<bool> release{false};
    std::atomic<int> callCount{0};

    Result<WaveformStats> generateToFile(
        const std::string &, int, const QString &, const CancelToken &cancel,
        std::function<void(float)>
    ) override {
        ++callCount;
        entered.store(true);
        while (!release.load() && !cancel.isCancelled()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        if (cancel.isCancelled()) {
            return Result<WaveformStats>::failure(ErrorCode::Cancelled, "Cancelled waveform");
        }
        WaveformStats s;
        s.sampleRate = 48000;
        s.channels = 2;
        return Result<WaveformStats>::success(s);
    }
};

}  // namespace

class TestMediaPipeline : public QObject {
    Q_OBJECT

private slots:
    void partialSidecarFailureKeepsAssetOnline() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString clip = makeMp4File(dir, QStringLiteral("shot1.mp4"));

        AssetRegistry reg;
        MediaCache cache(MediaCacheConfig{QDir(dir.path()).filePath(QStringLiteral("cache"))});
        ImportPipeline pipeline(
            reg, cache,
            std::make_shared<MockProber>(),
            std::make_shared<FailingThumbGen>(),
            nullptr
        );

        ImportRequest req;
        req.pathUtf8 = clip.toUtf8().toStdString();
        req.generateThumbnail = true;
        req.generateWaveform = false;
        req.computeFullSha256 = true;

        QVERIFY(pipeline.enqueueImport(req).ok());
        pipeline.waitForIdle();

        QCOMPARE(reg.count(), size_t{1});
        const auto all = reg.listAll();
        QCOMPARE(all[0].availability, MediaAvailability::Online);  // Primary stays Online!
        QCOMPARE(all[0].posterThumbnail.state, DerivedArtifactState::Failed);
        QCOMPARE(all[0].fullSha256.state, DerivedArtifactState::Ready);
        QVERIFY(!all[0].fingerprint.fullSha256.empty());
    }

    void heavyLaneDoesNotBlockFastLaneAndDeduplicates() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString clip1 = makeMp4File(dir, QStringLiteral("clip1.mp4"), "A");
        const QString clip2 = makeMp4File(dir, QStringLiteral("clip2.mp4"), "B");

        AssetRegistry reg;
        MediaCache cache(MediaCacheConfig{QDir(dir.path()).filePath(QStringLiteral("cache"))});
        auto wave = std::make_shared<BlockingWaveGen>();
        ImportPipelineConfig cfg;
        cfg.fastWorkers = 1;
        cfg.heavyWorkers = 1;
        ImportPipeline pipeline(reg, cache, std::make_shared<MockProber>(), nullptr, wave, cfg);

        ImportRequest r1{clip1.toUtf8().toStdString(), false, true, false, {}};
        QVERIFY(pipeline.enqueueImport(r1).ok());

        // Wait until clip1's heavy waveform job is blocked inside BlockingWaveGen.
        for (int i = 0; i < 200 && !wave->entered.load(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        QVERIFY(wave->entered.load());

        // Enqueue duplicate waveform job for clip1 -> must deduplicate (returns false).
        const auto clip1Id = reg.findByPath(clip1.toUtf8().toStdString());
        QVERIFY(clip1Id.has_value());
        const auto dupRes = pipeline.enqueueDerivedArtifact(*clip1Id, DerivedArtifactKind::Waveform);
        QVERIFY(dupRes.ok());
        QCOMPARE(*dupRes.value, false);

        // Fast lane must still register clip2 while heavy lane is blocked!
        ImportRequest r2{clip2.toUtf8().toStdString(), false, false, false, {}};
        QVERIFY(pipeline.enqueueImport(r2).ok());
        for (int i = 0; i < 200 && !reg.findByPath(clip2.toUtf8().toStdString()).has_value(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        QVERIFY(reg.findByPath(clip2.toUtf8().toStdString()).has_value());

        wave->release.store(true);
        pipeline.waitForIdle();
        QCOMPARE(wave->callCount.load(), 1);
    }

    void backpressureAndDuplicatePathHandling() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString clip = makeMp4File(dir, QStringLiteral("dup.mp4"));

        AssetRegistry reg;
        MediaCache cache(MediaCacheConfig{QDir(dir.path()).filePath(QStringLiteral("cache"))});
        ImportPipelineConfig cfg;
        cfg.duplicatePolicy = DuplicatePolicy::Skip;
        cfg.maxFastQueueSize = 1;
        ImportPipeline pipeline(reg, cache, std::make_shared<MockProber>(), nullptr, nullptr, cfg);

        std::mutex evMutex;
        bool sawDuplicate = false;
        pipeline.setEventCallback([&](const ImportEvent &ev) {
            std::lock_guard lock(evMutex);
            if (ev.diagnostic == MediaDiagnosticCode::DuplicateDetected) {
                sawDuplicate = true;
            }
        });

        ImportRequest req{clip.toUtf8().toStdString(), false, false, false, {}};
        QVERIFY(pipeline.enqueueImport(req).ok());
        pipeline.waitForIdle();

        QVERIFY(pipeline.enqueueImport(req).ok());
        pipeline.waitForIdle();

        QCOMPARE(reg.count(), size_t{1});
        QVERIFY(sawDuplicate);

        // Explicit backpressure check: blocking fast worker + maxFastQueueSize=1 rejects overflow.
        class BlockingProber final : public IMediaProber {
        public:
            std::atomic<bool> entered{false};
            std::atomic<bool> release{false};
            Result<MediaMetadata> probe(const std::string &, const CancelToken &cancel) override {
                entered.store(true);
                while (!release.load() && !cancel.isCancelled()) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                return Result<MediaMetadata>::failure(ErrorCode::Cancelled, "Released");
            }
        };

        auto blocker = std::make_shared<BlockingProber>();
        ImportPipelineConfig bpCfg;
        bpCfg.fastWorkers = 1;
        bpCfg.maxFastQueueSize = 1;
        ImportPipeline bpPipeline(reg, cache, blocker, nullptr, nullptr, bpCfg);

        const QString f1 = makeMp4File(dir, QStringLiteral("bp1.mp4"), "1");
        const QString f2 = makeMp4File(dir, QStringLiteral("bp2.mp4"), "2");
        const QString f3 = makeMp4File(dir, QStringLiteral("bp3.mp4"), "3");

        QVERIFY(bpPipeline.enqueueImport({f1.toUtf8().toStdString(), false, false, false, {}}).ok());
        for (int i = 0; i < 200 && !blocker->entered.load(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        QVERIFY(blocker->entered.load());
        // Queue holds f2 (size == maxFastQueueSize == 1).
        QVERIFY(bpPipeline.enqueueImport({f2.toUtf8().toStdString(), false, false, false, {}}).ok());
        // f3 must fail immediately with backpressure error.
        const auto overflow = bpPipeline.enqueueImport({f3.toUtf8().toStdString(), false, false, false, {}});
        QVERIFY(!overflow.ok());

        blocker->release.store(true);
        bpPipeline.waitForIdle();
    }
};

QTEST_MAIN(TestMediaPipeline)
#include "test_media_pipeline.moc"
