#include "commands/CommandStack.h"
#include "commands/TimelineCommands.h"
#include "project/ProjectSerializer.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest/QtTest>

using namespace studioflow::project;
using namespace studioflow::timeline;

namespace {

Project makeSampleProject() {
    Project p;
    p.id = "proj-rt";
    p.name = "Commercial Spot";
    p.createdAt = "2026-12-30T00:00:00.000Z";
    p.updatedAt = "2026-12-30T00:05:00.000Z";
    p.extraFields.insert(QStringLiteral("studio_client_code"), QStringLiteral("ACME-42"));

    AssetEntry a;
    a.id = "asset-1";
    a.backendAssetId = "backend-uuid-123";
    a.displayName = "A001.mov";
    a.uri = "file:///D:/Media/A001.mov";
    a.relativeHint = "../Media/A001.mov";
    a.availability = MediaAvailability::Online;
    a.fingerprint.sizeBytes = 10'000'000'000'000'000LL;  // > 2^53 to verify string-encoded int64!
    a.fingerprint.fastHash = "deadbeef";
    a.probe.frameRate = RationalRate{24000, 1001};
    a.probe.width = 3840;
    a.probe.height = 2160;
    a.probe.codec = "ProRes 422 HQ";
    a.probe.hasVideo = true;
    a.probe.hasAudio = true;
    a.extraFields.insert(QStringLiteral("reel"), QStringLiteral("A001"));
    p.assets.push_back(a);

    Sequence seq;
    seq.id = "seq-1";
    seq.name = "Director Cut";
    seq.frameRate = RationalRate{24000, 1001};
    seq.sampleRate = 48000;
    seq.canvas = CanvasSize{3840, 2160};
    seq.startTimecode = RationalTime{86400, 24};

    Track v1;
    v1.id = "v1";
    v1.kind = TrackKind::Video;
    v1.name = "V1";

    Clip c1;
    c1.id = "c1";
    c1.name = "Opening";
    c1.mediaRef = MediaRef::forAsset("asset-1");
    c1.sourceRange = TimeRange{RationalTime{1001, 24000}, RationalTime{120120, 24000}};
    c1.timelineStart = RationalTime{0, 24000};
    c1.speedRatio = RationalRate{1, 1};
    c1.linkGroupId = "link-1";
    c1.transform.opacity = 0.85;
    c1.audioGainDb = -1.5;
    c1.extraFields.insert(QStringLiteral("custom_tag"), QStringLiteral("hero"));
    v1.clips.push_back(c1);

    Marker m;
    m.id = "m1";
    m.name = "VO Cue";
    m.position = RationalTime{24024, 24000};
    m.duration = RationalTime::zero(24000);
    seq.markers.push_back(m);

    seq.tracks.push_back(v1);
    p.sequences.push_back(seq);
    return p;
}

}  // namespace

class TestProject : public QObject {
    Q_OBJECT

private slots:
    void jsonRoundTripPreservesRationalsInt64AndExtras() {
        const Project original = makeSampleProject();
        const QByteArray bytes = serializeProjectToBytes(original);
        const auto loaded = deserializeProjectFromBytes(bytes);

        QVERIFY2(loaded.ok(), loaded.ok() ? "" : loaded.error->message.c_str());
        const Project &p = *loaded.value;
        QCOMPARE(p.id, original.id);
        QCOMPARE(p.name, original.name);
        QCOMPARE(p.extraFields.value(QStringLiteral("studio_client_code")).toString(), QStringLiteral("ACME-42"));

        QCOMPARE(p.assets.size(), size_t{1});
        QCOMPARE(p.assets[0].fingerprint.sizeBytes, int64_t{10'000'000'000'000'000});
        QCOMPARE(*p.assets[0].probe.frameRate, (RationalRate{24000, 1001}));
        QCOMPARE(p.assets[0].extraFields.value(QStringLiteral("reel")).toString(), QStringLiteral("A001"));

        QCOMPARE(p.sequences[0].frameRate, (RationalRate{24000, 1001}));
        QCOMPARE(p.sequences[0].tracks[0].clips[0].sourceRange.start, (RationalTime{1001, 24000}));
        QCOMPARE(p.sequences[0].tracks[0].clips[0].extraFields.value(QStringLiteral("custom_tag")).toString(), QStringLiteral("hero"));
        QCOMPARE(p.sequences[0].markers.size(), size_t{1});
    }

    void rejectsCorruptSchemaAndInvalidInvariants() {
        QVERIFY(!deserializeProjectFromBytes("not json").ok());

        // Missing schema_version.
        QJsonObject missingVer;
        missingVer.insert(QStringLiteral("project_id"), QStringLiteral("p1"));
        QVERIFY(!deserializeProjectFromJson(missingVer).ok());

        // Unsupported future version.
        QJsonObject futureVer;
        futureVer.insert(QStringLiteral("schema_version"), 99);
        futureVer.insert(QStringLiteral("project_id"), QStringLiteral("p1"));
        const auto futureRes = deserializeProjectFromJson(futureVer);
        QVERIFY(!futureRes.ok());
        QCOMPARE(futureRes.error->code, ErrorCode::UnsupportedVersion);

        // Zero timescale rejected.
        QJsonObject bad = serializeProjectToJson(makeSampleProject());
        QJsonArray seqs = bad.value(QStringLiteral("sequences")).toArray();
        QJsonObject s0 = seqs[0].toObject();
        QJsonObject fps = s0.value(QStringLiteral("frame_rate")).toObject();
        fps.insert(QStringLiteral("den"), 0);
        s0.insert(QStringLiteral("frame_rate"), fps);
        seqs[0] = s0;
        bad.insert(QStringLiteral("sequences"), seqs);
        QVERIFY(!deserializeProjectFromJson(bad).ok());
    }

    void schemaMigrationRunsChain() {
        SchemaMigrator migrator;
        migrator.registerMigration(0, [](const QJsonObject &in) {
            QJsonObject out = in;
            if (!out.contains(QStringLiteral("name"))) {
                out.insert(QStringLiteral("name"), QStringLiteral("Migrated Project"));
            }
            return Result<QJsonObject>::success(out);
        });

        QJsonObject v0;
        v0.insert(QStringLiteral("schema_version"), 0);
        v0.insert(QStringLiteral("project_id"), QStringLiteral("legacy-1"));
        v0.insert(QStringLiteral("assets"), QJsonArray{});
        v0.insert(QStringLiteral("sequences"), QJsonArray{});

        const auto loaded = deserializeProjectFromJson(v0, &migrator, 1);
        QVERIFY2(loaded.ok(), loaded.ok() ? "" : loaded.error->message.c_str());
        QCOMPARE(loaded.value->name, std::string("Migrated Project"));
    }

    void atomicSaveLoadAutosaveRotationAndLockfile() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString projectPath = QDir(tempDir.path()).filePath(QStringLiteral("project.sfproj.json"));
        const Project p = makeSampleProject();

        QVERIFY(saveProjectAtomic(projectPath, p, true).ok());
        QVERIFY(QFileInfo::exists(projectPath));

        // Second save creates .bak backup of the previous file.
        Project updated = p;
        updated.name = "Commercial Spot v2";
        QVERIFY(saveProjectAtomic(projectPath, updated, true).ok());
        QVERIFY(QFileInfo::exists(projectPath + QStringLiteral(".bak")));

        const auto reloaded = loadProjectFromFile(projectPath);
        QVERIFY2(reloaded.ok(), reloaded.ok() ? "" : reloaded.error->message.c_str());
        QCOMPARE(reloaded.value->name, std::string("Commercial Spot v2"));

        // Autosave rotation keeps only maxSnapshots newest files.
        const QString autosaveDir = QDir(tempDir.path()).filePath(QStringLiteral("autosaves"));
        for (int i = 0; i < 5; ++i) {
            QVERIFY(writeAutosaveSnapshot(autosaveDir, updated, 3).ok());
        }
        QCOMPARE(listAutosaveSnapshots(autosaveDir).size(), size_t{3});

        // Session lock acquire / read / release.
        const QString lockPath = QDir(tempDir.path()).filePath(QStringLiteral(".session.lock"));
        QVERIFY(SessionLock::acquire(lockPath, 12345).ok());
        const auto info = SessionLock::read(lockPath);
        QVERIFY(info.ok());
        QCOMPARE(info.value->pid, qint64{12345});
        SessionLock::release(lockPath);
        QVERIFY(!SessionLock::read(lockPath).ok());
    }

    void strictBooleanValidationAndDefaults() {
        // 1. Valid explicit booleans (both true and false) round-trip intact.
        Project explicitProj = makeSampleProject();
        explicitProj.assets[0].probe.isVfr = true;
        explicitProj.assets[0].probe.hasVideo = false;
        explicitProj.assets[0].probe.hasAudio = true;
        explicitProj.sequences[0].tracks[0].enabled = false;
        explicitProj.sequences[0].tracks[0].locked = true;
        explicitProj.sequences[0].tracks[0].muted = true;
        explicitProj.sequences[0].tracks[0].solo = true;
        explicitProj.sequences[0].tracks[0].clips[0].enabled = false;

        const auto roundTrip = deserializeProjectFromBytes(serializeProjectToBytes(explicitProj));
        QVERIFY2(roundTrip.ok(), roundTrip.ok() ? "" : roundTrip.error->message.c_str());
        QCOMPARE(roundTrip.value->assets[0].probe.isVfr, true);
        QCOMPARE(roundTrip.value->assets[0].probe.hasVideo, false);
        QCOMPARE(roundTrip.value->assets[0].probe.hasAudio, true);
        QCOMPARE(roundTrip.value->sequences[0].tracks[0].enabled, false);
        QCOMPARE(roundTrip.value->sequences[0].tracks[0].locked, true);
        QCOMPARE(roundTrip.value->sequences[0].tracks[0].muted, true);
        QCOMPARE(roundTrip.value->sequences[0].tracks[0].solo, true);
        QCOMPARE(roundTrip.value->sequences[0].tracks[0].clips[0].enabled, false);

        // 2. Missing optional boolean fields fall back to documented defaults.
        QJsonObject defaultsRoot = serializeProjectToJson(makeSampleProject());
        QJsonArray assets = defaultsRoot.value(QStringLiteral("assets")).toArray();
        QJsonObject a0 = assets[0].toObject();
        QJsonObject pr0 = a0.value(QStringLiteral("probe")).toObject();
        pr0.remove(QStringLiteral("is_vfr"));
        pr0.remove(QStringLiteral("has_video"));
        pr0.remove(QStringLiteral("has_audio"));
        a0.insert(QStringLiteral("probe"), pr0);
        assets[0] = a0;
        defaultsRoot.insert(QStringLiteral("assets"), assets);

        QJsonArray seqs = defaultsRoot.value(QStringLiteral("sequences")).toArray();
        QJsonObject s0 = seqs[0].toObject();
        QJsonArray tracks = s0.value(QStringLiteral("tracks")).toArray();
        QJsonObject t0 = tracks[0].toObject();
        t0.remove(QStringLiteral("enabled"));
        t0.remove(QStringLiteral("locked"));
        t0.remove(QStringLiteral("muted"));
        t0.remove(QStringLiteral("solo"));
        QJsonArray clips = t0.value(QStringLiteral("clips")).toArray();
        QJsonObject c0 = clips[0].toObject();
        c0.remove(QStringLiteral("enabled"));
        clips[0] = c0;
        t0.insert(QStringLiteral("clips"), clips);
        tracks[0] = t0;
        s0.insert(QStringLiteral("tracks"), tracks);
        seqs[0] = s0;
        defaultsRoot.insert(QStringLiteral("sequences"), seqs);

        const auto defaultsRes = deserializeProjectFromJson(defaultsRoot);
        QVERIFY2(defaultsRes.ok(), defaultsRes.ok() ? "" : defaultsRes.error->message.c_str());
        QCOMPARE(defaultsRes.value->assets[0].probe.isVfr, false);
        QCOMPARE(defaultsRes.value->assets[0].probe.hasVideo, false);
        QCOMPARE(defaultsRes.value->assets[0].probe.hasAudio, false);
        QCOMPARE(defaultsRes.value->sequences[0].tracks[0].enabled, true);
        QCOMPARE(defaultsRes.value->sequences[0].tracks[0].locked, false);
        QCOMPARE(defaultsRes.value->sequences[0].tracks[0].muted, false);
        QCOMPARE(defaultsRes.value->sequences[0].tracks[0].solo, false);
        QCOMPARE(defaultsRes.value->sequences[0].tracks[0].clips[0].enabled, true);

        // 3. Invalid JSON types must be rejected with ErrorCode::SchemaError.
        const QJsonValue invalidValues[] = {
            QJsonValue(QStringLiteral("true")),
            QJsonValue(1),
            QJsonValue(QJsonValue::Null),
            QJsonValue(QJsonArray{}),
            QJsonValue(QJsonObject{}),
        };

        for (const QJsonValue &badVal : invalidValues) {
            // probe.is_vfr
            QJsonObject badProbe = serializeProjectToJson(makeSampleProject());
            QJsonArray pAssets = badProbe.value(QStringLiteral("assets")).toArray();
            QJsonObject pa0 = pAssets[0].toObject();
            QJsonObject ppr0 = pa0.value(QStringLiteral("probe")).toObject();
            ppr0.insert(QStringLiteral("is_vfr"), badVal);
            pa0.insert(QStringLiteral("probe"), ppr0);
            pAssets[0] = pa0;
            badProbe.insert(QStringLiteral("assets"), pAssets);
            const auto probeRes = deserializeProjectFromJson(badProbe);
            QVERIFY(!probeRes.ok());
            QCOMPARE(probeRes.error->code, ErrorCode::SchemaError);

            // clip.enabled
            QJsonObject badClip = serializeProjectToJson(makeSampleProject());
            QJsonArray cSeqs = badClip.value(QStringLiteral("sequences")).toArray();
            QJsonObject cs0 = cSeqs[0].toObject();
            QJsonArray cTracks = cs0.value(QStringLiteral("tracks")).toArray();
            QJsonObject ct0 = cTracks[0].toObject();
            QJsonArray cClips = ct0.value(QStringLiteral("clips")).toArray();
            QJsonObject cc0 = cClips[0].toObject();
            cc0.insert(QStringLiteral("enabled"), badVal);
            cClips[0] = cc0;
            ct0.insert(QStringLiteral("clips"), cClips);
            cTracks[0] = ct0;
            cs0.insert(QStringLiteral("tracks"), cTracks);
            cSeqs[0] = cs0;
            badClip.insert(QStringLiteral("sequences"), cSeqs);
            const auto clipRes = deserializeProjectFromJson(badClip);
            QVERIFY(!clipRes.ok());
            QCOMPARE(clipRes.error->code, ErrorCode::SchemaError);

            // track.muted and track.locked
            for (const char *flag : {"muted", "locked", "enabled", "solo"}) {
                QJsonObject badTrack = serializeProjectToJson(makeSampleProject());
                QJsonArray tSeqs = badTrack.value(QStringLiteral("sequences")).toArray();
                QJsonObject ts0 = tSeqs[0].toObject();
                QJsonArray tTracks = ts0.value(QStringLiteral("tracks")).toArray();
                QJsonObject tt0 = tTracks[0].toObject();
                tt0.insert(QLatin1String(flag), badVal);
                tTracks[0] = tt0;
                ts0.insert(QStringLiteral("tracks"), tTracks);
                tSeqs[0] = ts0;
                badTrack.insert(QStringLiteral("sequences"), tSeqs);
                const auto trackRes = deserializeProjectFromJson(badTrack);
                QVERIFY(!trackRes.ok());
                QCOMPARE(trackRes.error->code, ErrorCode::SchemaError);
            }
        }
    }
};

QTEST_MAIN(TestProject)
#include "test_project.moc"
