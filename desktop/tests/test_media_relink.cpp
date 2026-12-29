#include "media/MediaHasher.h"
#include "media/RelinkService.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest/QtTest>

using namespace studioflow::media;

namespace {

QString writeFile(const QString &dirPath, const QString &relPath, const QByteArray &data) {
    const QString full = QDir(dirPath).filePath(relPath);
    QDir().mkpath(QFileInfo(full).path());
    QFile f(full);
    if (!f.open(QIODevice::WriteOnly)) {
        return {};
    }
    f.write(data);
    f.close();
    return full;
}

}  // namespace

class TestMediaRelink : public QObject {
    Q_OBJECT

private slots:
    void availabilitySweepDetectsOnlineProxyOfflineAndModified() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        const QByteArray payload("studioflow-original-bytes");
        const QString orig = writeFile(dir.path(), QStringLiteral("orig.mov"), payload);
        const QString proxy = writeFile(dir.path(), QStringLiteral("proxy.mov"), QByteArray("proxy-bytes"));

        AssetRecord online;
        online.id = "a-online";
        online.canonicalPath = orig.toUtf8().toStdString();
        online.fingerprint.sizeBytes = static_cast<int64_t>(payload.size());
        online.fingerprint.fastHash = *computeFastHash(online.canonicalPath).value;
        QCOMPARE(RelinkService::checkAssetAvailability(online).availability, MediaAvailability::Online);

        // Modified on disk preserves identity and reports ModifiedOnDisk.
        AssetRecord modified = online;
        modified.id = "a-mod";
        modified.fingerprint.sizeBytes = static_cast<int64_t>(payload.size()) + 100;
        const auto modCheck = RelinkService::checkAssetAvailability(modified);
        QCOMPARE(modCheck.availability, MediaAvailability::ModifiedOnDisk);
        QCOMPARE(modCheck.diagnostic, MediaDiagnosticCode::ModifiedOnDisk);

        // Missing original with existing proxy -> ProxyOnly.
        AssetRecord proxyOnly;
        proxyOnly.id = "a-proxy";
        proxyOnly.canonicalPath = QDir(dir.path()).filePath(QStringLiteral("missing.mov")).toUtf8().toStdString();
        proxyOnly.proxyPath = proxy.toUtf8().toStdString();
        QCOMPARE(RelinkService::checkAssetAvailability(proxyOnly).availability, MediaAvailability::ProxyOnly);

        // Both missing -> Offline.
        AssetRecord offline;
        offline.id = "a-off";
        offline.canonicalPath = QDir(dir.path()).filePath(QStringLiteral("gone.mov")).toUtf8().toStdString();
        QCOMPARE(RelinkService::checkAssetAvailability(offline).availability, MediaAvailability::Offline);
    }

    void confidenceScoringDistinguishesVerifiedCandidateMediumAndLow() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        const QByteArray exactBytes("EXACT-CONTENT-123456");
        const QByteArray sameSizeDiff("OTHER-CONTENT-123456");
        const QByteArray diffSize("SHORT");

        const QString exactRenamed = writeFile(dir.path(), QStringLiteral("renamed_copy.mov"), exactBytes);
        writeFile(dir.path(), QStringLiteral("sub/shot_a.mov"), sameSizeDiff);
        writeFile(dir.path(), QStringLiteral("other/shot_a.mov"), diffSize);

        AssetRecord target;
        target.id = "target-1";
        target.displayName = "shot_a.mov";
        target.fingerprint.sizeBytes = static_cast<int64_t>(exactBytes.size());
        target.fingerprint.fastHash = *computeFastHash(exactRenamed.toUtf8().toStdString()).value;
        target.fingerprint.fullSha256 = *computeFullSha256(exactRenamed.toUtf8().toStdString()).value;

        const auto res = RelinkService::findCandidates(target, dir.path().toUtf8().toStdString());
        QVERIFY2(res.ok(), res.ok() ? "" : res.error->message.c_str());
        QCOMPARE(res.value->size(), size_t{3});

        // Ranked highest -> lowest: VerifiedExact, Medium (name+size), Low (name only).
        QCOMPARE((*res.value)[0].confidence, RelinkConfidence::VerifiedExact);
        QVERIFY((*res.value)[0].isAutoEligible());
        QCOMPARE((*res.value)[1].confidence, RelinkConfidence::Medium);
        QVERIFY(!(*res.value)[1].isAutoEligible());
        QCOMPARE((*res.value)[2].confidence, RelinkConfidence::Low);
        QVERIFY(!(*res.value)[2].isAutoEligible());

        // Without fullSha256, fastHash match is CandidateHigh (NOT auto-eligible!).
        target.fingerprint.fullSha256.clear();
        const auto noShaRes = RelinkService::findCandidates(target, dir.path().toUtf8().toStdString());
        QVERIFY(noShaRes.ok());
        QCOMPARE((*noShaRes.value)[0].confidence, RelinkConfidence::CandidateHigh);
        QVERIFY(!(*noShaRes.value)[0].isAutoEligible());
    }

    void prefixMappingForSiblingRelink() {
        const auto mapping = RelinkService::derivePrefixMapping(
            "D:/OldDrive/Shoot2026/CamA/01.mov",
            "E:/Archive/Shoot2026/CamA/01.mov"
        );
        QVERIFY(mapping.has_value());
        QCOMPARE(mapping->oldPrefix, std::string("D:/OldDrive"));
        QCOMPARE(mapping->newPrefix, std::string("E:/Archive"));

        const auto sibling = RelinkService::applyPrefixMapping(
            "D:/OldDrive/Shoot2026/CamB/02.mov",
            *mapping
        );
        QVERIFY(sibling.has_value());
        QCOMPARE(*sibling, std::string("E:/Archive/Shoot2026/CamB/02.mov"));

        // Non-matching prefix returns nullopt.
        QVERIFY(!RelinkService::applyPrefixMapping("F:/Unrelated/03.mov", *mapping).has_value());
    }
};

QTEST_MAIN(TestMediaRelink)
#include "test_media_relink.moc"
