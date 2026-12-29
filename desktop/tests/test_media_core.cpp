#include "media/AssetRegistry.h"
#include "media/MediaHasher.h"
#include "media/MediaValidator.h"
#include "media/PathUtils.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <array>
#include <cstdint>
#include <stop_token>
#include <thread>
#include <vector>

using namespace studioflow::media;

namespace {

QString writeTempBytes(const QTemporaryDir &dir, const QString &name, const QByteArray &bytes) {
    const QString path = QDir(dir.path()).filePath(name);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        return {};
    }
    f.write(bytes);
    f.close();
    return path;
}

QByteArray makeFakeMp4Header(const QByteArray &extra = {}) {
    QByteArray b("\x00\x00\x00\x18""ftypisom\x00\x00\x02\x00""isomiso2mp41", 24);
    b.append(extra);
    return b;
}

}  // namespace

class TestMediaCore : public QObject {
    Q_OBJECT

private slots:
    void pathUtilsUnicodeRelativeAndLongPaths() {
        const std::string utf8 = "D:/Projects/日本語_Shoot/é_clip.mov";
        QCOMPARE(extractFilenameUtf8(utf8), std::string("é_clip.mov"));
        QCOMPARE(extractLowerExtension("D:/dir/CLIP.MP4"), std::string(".mp4"));
        QVERIFY(!pathToFileUri(utf8).empty());

        const std::string rel = computeRelativeHint("D:/Projects/Show", "D:/Projects/Show/Media/A001.mov");
        QCOMPARE(rel, std::string("Media/A001.mov"));
        QCOMPARE(resolveRelativeHint("D:/Projects/Show", rel), std::string("D:/Projects/Show/Media/A001.mov"));

#ifdef Q_OS_WIN
        std::string veryLong = "D:/";
        veryLong.append(260, 'a');
        veryLong.append(".mp4");
        QVERIFY(toWinLongPath(veryLong).startsWith(QStringLiteral(R"(\\?\)")));
        QCOMPARE(normalizePathUtf8(toWinLongPath(veryLong).toUtf8().toStdString()), normalizePathUtf8(veryLong));
#endif
    }

    void validatorMagicSniffingAndEdgeCases() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        // Missing file -> MediaOffline.
        const auto missing = validateMediaFile(QDir(dir.path()).filePath(QStringLiteral("nope.mp4")).toUtf8().toStdString());
        QVERIFY(!missing.ok());
        QCOMPARE(missing.error->code, ErrorCode::MediaOffline);

        // Directory -> InvalidArgument.
        const auto isDir = validateMediaFile(dir.path().toUtf8().toStdString());
        QVERIFY(!isDir.ok());
        QCOMPARE(isDir.error->code, ErrorCode::InvalidArgument);

        // Zero-byte file -> CorruptMedia.
        const QString zeroPath = writeTempBytes(dir, QStringLiteral("empty.mp4"), {});
        const auto zeroRes = validateMediaFile(zeroPath.toUtf8().toStdString());
        QVERIFY(!zeroRes.ok());
        QCOMPARE(zeroRes.error->code, ErrorCode::CorruptMedia);

        // Disguised text file renamed .mp4 -> UnsupportedFormat.
        const QString fakePath = writeTempBytes(dir, QStringLiteral("fake.mp4"), QByteArray("not really a video"));
        const auto fakeRes = validateMediaFile(fakePath.toUtf8().toStdString());
        QVERIFY(!fakeRes.ok());
        QCOMPARE(fakeRes.error->code, ErrorCode::UnsupportedFormat);

        // Valid MP4 magic bytes.
        const QString mp4Path = writeTempBytes(dir, QStringLiteral("real.mp4"), makeFakeMp4Header("payload"));
        const auto mp4Res = validateMediaFile(mp4Path.toUtf8().toStdString());
        QVERIFY2(mp4Res.ok(), mp4Res.ok() ? "" : mp4Res.error->message.c_str());
        QCOMPARE(mp4Res.value->detectedContainer, ContainerKind::Mp4);
        QCOMPARE(mp4Res.value->diagnostic, MediaDiagnosticCode::None);

        // Valid PNG bytes saved with .mp4 extension -> accepted with DisguisedExtension diagnostic.
        QByteArray png("\x89PNG\r\n\x1a\n""\x00\x00\x00\x0dIHDR", 16);
        const QString mismatched = writeTempBytes(dir, QStringLiteral("png_as_mp4.mp4"), png);
        const auto misRes = validateMediaFile(mismatched.toUtf8().toStdString());
        QVERIFY(misRes.ok());
        QCOMPARE(misRes.value->detectedContainer, ContainerKind::Png);
        QCOMPARE(misRes.value->diagnostic, MediaDiagnosticCode::DisguisedExtension);

        // Direct sniff checks: WAV, FLAC, MKV, WebM, MOV, MP3, MXF.
        const QByteArray wav("RIFF\x24\x00\x00\x00WAVEfmt ", 16);
        QCOMPARE(sniffContainerMagic(std::span<const uint8_t>(reinterpret_cast<const uint8_t *>(wav.constData()), static_cast<size_t>(wav.size()))), ContainerKind::Wav);

        const QByteArray flac("fLaC\x00\x00\x00\x22", 8);
        QCOMPARE(sniffContainerMagic(std::span<const uint8_t>(reinterpret_cast<const uint8_t *>(flac.constData()), static_cast<size_t>(flac.size()))), ContainerKind::Flac);

        const std::array<uint8_t, 12> mkv = {0x1A, 0x45, 0xDF, 0xA3, 0x01, 0x00, 0x00, 0x00, 'm', 'k', 'v', ' '};
        QCOMPARE(sniffContainerMagic(mkv), ContainerKind::Mkv);

        const std::array<uint8_t, 12> webm = {0x1A, 0x45, 0xDF, 0xA3, 0x01, 0x00, 'w', 'e', 'b', 'm', 0x00, 0x00};
        QCOMPARE(sniffContainerMagic(webm), ContainerKind::Webm);

        const QByteArray mov("\x00\x00\x00\x14""ftypqt  \x00\x00\x00\x00qt  ", 20);
        QCOMPARE(sniffContainerMagic(std::span<const uint8_t>(reinterpret_cast<const uint8_t *>(mov.constData()), static_cast<size_t>(mov.size()))), ContainerKind::Mov);
    }

    void hasherKnownVectorFastHashAndCancel() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        // NIST SHA-256("abc") test vector.
        const QString abcPath = writeTempBytes(dir, QStringLiteral("abc.bin"), QByteArray("abc"));
        const auto sha = computeFullSha256(abcPath.toUtf8().toStdString());
        QVERIFY(sha.ok());
        QCOMPARE(*sha.value, std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));

        // Pre-cancelled token aborts immediately.
        std::stop_source ss;
        ss.request_stop();
        CancelToken cancel{ss.get_token(), {}};
        const auto cancelled = computeFullSha256(abcPath.toUtf8().toStdString(), cancel);
        QVERIFY(!cancelled.ok());
        QCOMPARE(cancelled.error->code, ErrorCode::Cancelled);

        // Two large files differing ONLY outside head/mid/tail 64 KiB windows share fastHash
        // but MUST differ on full SHA-256 (proving fastHash is a candidate hint only!).
        QByteArray bufA(512 * 1024, '\x11');
        QByteArray bufB = bufA;
        bufB[100 * 1024] = '\x99';  // Outside head [0..64K], mid [224K..288K], tail [448K..512K].
        const QString pA = writeTempBytes(dir, QStringLiteral("a.bin"), bufA);
        const QString pB = writeTempBytes(dir, QStringLiteral("b.bin"), bufB);

        const auto fhA = computeFastHash(pA.toUtf8().toStdString());
        const auto fhB = computeFastHash(pB.toUtf8().toStdString());
        QVERIFY(fhA.ok() && fhB.ok());
        QCOMPARE(*fhA.value, *fhB.value);

        const auto shaA = computeFullSha256(pA.toUtf8().toStdString());
        const auto shaB = computeFullSha256(pB.toUtf8().toStdString());
        QVERIFY(shaA.ok() && shaB.ok());
        QVERIFY(*shaA.value != *shaB.value);
    }

    void registryImmutableIdsIndicesAndConcurrency() {
        AssetRegistry reg;
        AssetRecord r;
        r.id = "asset-fixed";
        r.canonicalPath = "D:/Shoot/clip_01.mov";
        r.fingerprint.sizeBytes = 1024;
        r.fingerprint.fastHash = "fast-abc";
        r.availability = MediaAvailability::Online;
        QVERIFY(reg.add(r).ok());
        QVERIFY(!reg.add(r).ok());  // Duplicate id rejected.

        // Relinking updates path while keeping AssetId immutable.
        QVERIFY(reg.updateLocation("asset-fixed", "E:/Archive/clip_01.mov", "clip_01.mov", MediaAvailability::Online).ok());
        QVERIFY(!reg.findByPath("D:/Shoot/clip_01.mov").has_value());
        QCOMPARE(*reg.findByPath("E:/Archive/clip_01.mov"), std::string("asset-fixed"));
        QCOMPARE(reg.findCandidatesByFastHash("fast-abc", 1024).size(), size_t{1});

        // Artifact failure does not alter primary availability.
        QVERIFY(reg.updateArtifactStatus(
            "asset-fixed",
            DerivedArtifactKind::PosterThumbnail,
            DerivedArtifactStatus{DerivedArtifactState::Failed, "k1", "disk full"}
        ).ok());
        const auto snap = reg.get("asset-fixed");
        QVERIFY(snap.has_value());
        QCOMPARE(snap->availability, MediaAvailability::Online);
        QCOMPARE(snap->posterThumbnail.state, DerivedArtifactState::Failed);

        // Concurrent readers & writers remain safe.
        std::vector<std::thread> threads;
        for (int t = 0; t < 4; ++t) {
            threads.emplace_back([&reg, t]() {
                for (int i = 0; i < 50; ++i) {
                    AssetRecord a;
                    a.canonicalPath = "D:/Pool/t" + std::to_string(t) + "_" + std::to_string(i) + ".mov";
                    (void)reg.add(std::move(a));
                    (void)reg.listAll();
                }
            });
        }
        for (auto &th : threads) {
            th.join();
        }
        QCOMPARE(reg.count(), size_t{201});
    }
};

QTEST_MAIN(TestMediaCore)
#include "test_media_core.moc"
