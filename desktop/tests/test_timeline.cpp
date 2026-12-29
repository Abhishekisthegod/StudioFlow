#include "timeline/Model.h"
#include "timeline/Snapshot.h"
#include "timeline/Validation.h"

#include <QtTest/QtTest>

#include <cstdint>

using namespace studioflow::timeline;

namespace {

Project makeValidProject() {
    Project p;
    p.id = "proj-1";
    p.name = "Horizon";

    AssetEntry asset;
    asset.id = "asset-1";
    asset.displayName = "shot_a.mov";
    asset.availability = MediaAvailability::Online;
    p.assets.push_back(asset);

    Sequence seq;
    seq.id = "seq-1";
    seq.name = "Main Edit";
    seq.frameRate = RationalRate{24000, 1001};

    Track v1;
    v1.id = "track-v1";
    v1.kind = TrackKind::Video;
    v1.name = "V1";

    Clip c1;
    c1.id = "clip-1";
    c1.name = "Shot A";
    c1.mediaRef = MediaRef::forAsset("asset-1");
    c1.sourceRange = TimeRange{RationalTime{0, 24000}, RationalTime{24024, 24000}};
    c1.timelineStart = RationalTime{0, 24000};
    v1.clips.push_back(c1);

    Clip c2;
    c2.id = "clip-2";
    c2.name = "Shot B";
    c2.mediaRef = MediaRef::forAsset("asset-1");
    c2.sourceRange = TimeRange{RationalTime{24024, 24000}, RationalTime{48048, 24000}};
    c2.timelineStart = RationalTime{24024, 24000};
    v1.clips.push_back(c2);

    Track a1;
    a1.id = "track-a1";
    a1.kind = TrackKind::Audio;
    a1.name = "A1";

    seq.tracks.push_back(v1);
    seq.tracks.push_back(a1);
    p.sequences.push_back(seq);
    return p;
}

}  // namespace

class TestTimeline : public QObject {
    Q_OBJECT

private slots:
    void validProjectAndBinarySearch() {
        const Project p = makeValidProject();
        const ValidationReport report = validateProject(p);
        QVERIFY2(report.isValid(), report.summary().c_str());

        const Sequence *seq = p.findSequence("seq-1");
        QVERIFY(seq != nullptr);
        const Track *v1 = seq->findTrack("track-v1");
        QVERIFY(v1 != nullptr);

        QCOMPARE(v1->clipAt(RationalTime{0, 24000})->id, std::string("clip-1"));
        QCOMPARE(v1->clipAt(RationalTime{24023, 24000})->id, std::string("clip-1"));
        QCOMPARE(v1->clipAt(RationalTime{24024, 24000})->id, std::string("clip-2"));
        QVERIFY(v1->clipAt(RationalTime{72072, 24000}) == nullptr);
        QCOMPARE(seq->duration(), (RationalTime{72072, 24000}));
    }

    void speedRatioScalesTimelineDuration() {
        Clip clip;
        clip.id = "clip-speed";
        clip.mediaRef = MediaRef::forAsset("asset-1");
        clip.sourceRange = TimeRange{RationalTime{0, 24}, RationalTime{48, 24}};
        clip.timelineStart = RationalTime{0, 24};
        clip.speedRatio = RationalRate{2, 1};  // 2x faster -> half duration on timeline.

        QCOMPARE(*clip.timelineDuration(), (RationalTime{24, 24}));
        QCOMPARE(*clip.timelineEnd(), (RationalTime{24, 24}));

        // Odd-duration clip at 2x speed: 47/24 scaled by 1/2 rounds to 24/24 (keeps source timescale).
        Clip oddDouble = clip;
        oddDouble.sourceRange.duration = RationalTime{47, 24};
        QCOMPARE(*oddDouble.timelineDuration(), (RationalTime{24, 24}));
        QCOMPARE(oddDouble.timelineDuration()->timescale, int64_t{24});

        // Slow motion 1/2x speed on odd duration is exact: 47/24 scaled by 2/1 = 94/24.
        Clip oddHalfSpeed = clip;
        oddHalfSpeed.sourceRange.duration = RationalTime{47, 24};
        oddHalfSpeed.speedRatio = RationalRate{1, 2};
        QCOMPARE(*oddHalfSpeed.timelineDuration(), (RationalTime{94, 24}));

        // Fractional 3/2x speed on 10/24 -> 10 * (2/3) = 6.666... -> rounds to 7/24.
        Clip fracSpeed = clip;
        fracSpeed.sourceRange.duration = RationalTime{10, 24};
        fracSpeed.speedRatio = RationalRate{3, 2};
        QCOMPARE(*fracSpeed.timelineDuration(), (RationalTime{7, 24}));

        // Exact fractional multiple: 9/24 at 3/2x speed -> 9 * (2/3) = 6/24 exactly.
        Clip fracExact = clip;
        fracExact.sourceRange.duration = RationalTime{9, 24};
        fracExact.speedRatio = RationalRate{3, 2};
        QCOMPARE(*fracExact.timelineDuration(), (RationalTime{6, 24}));
    }

    void transitionValidationGuarantees() {
        auto hasCode = [](const ValidationReport &report, ErrorCode code) {
            for (const auto &issue : report.issues) {
                if (issue.code == code) {
                    return true;
                }
            }
            return false;
        };

        // 1. Valid transition between two distinct clips on the same track passes.
        Project p = makeValidProject();
        Transition valid;
        valid.id = "tr-1";
        valid.outgoingClipId = "clip-1";
        valid.incomingClipId = "clip-2";
        valid.kind = TransitionKind::CrossDissolve;
        valid.duration = RationalTime{12012, 24000};
        p.sequences[0].tracks[0].transitions.push_back(valid);
        QVERIFY2(validateProject(p).isValid(), validateProject(p).summary().c_str());

        // 2. Empty transition id rejected.
        Project emptyId = p;
        emptyId.sequences[0].tracks[0].transitions[0].id.clear();
        QVERIFY(hasCode(validateProject(emptyId), ErrorCode::InvalidArgument));

        // 3. Duplicate transition id on the same track rejected.
        Project dupId = p;
        dupId.sequences[0].tracks[0].transitions.push_back(valid);
        QVERIFY(hasCode(validateProject(dupId), ErrorCode::AlreadyExists));

        // 4. Zero / negative / invalid duration rejected.
        Project zeroDur = p;
        zeroDur.sequences[0].tracks[0].transitions[0].duration = RationalTime{0, 24000};
        QVERIFY(hasCode(validateProject(zeroDur), ErrorCode::InvalidTime));

        Project negDur = p;
        negDur.sequences[0].tracks[0].transitions[0].duration = RationalTime{-5, 24000};
        QVERIFY(hasCode(validateProject(negDur), ErrorCode::InvalidTime));

        // 5. Missing clip or clip on another track rejected.
        Project missingClip = p;
        missingClip.sequences[0].tracks[0].transitions[0].incomingClipId = "nonexistent";
        QVERIFY(hasCode(validateProject(missingClip), ErrorCode::NotFound));

        Project crossTrack = p;
        Clip audioClip;
        audioClip.id = "audio-1";
        audioClip.mediaRef = MediaRef::forAsset("asset-1");
        audioClip.sourceRange = TimeRange{RationalTime{0, 24000}, RationalTime{24024, 24000}};
        audioClip.timelineStart = RationalTime{0, 24000};
        crossTrack.sequences[0].tracks[1].clips.push_back(audioClip);
        crossTrack.sequences[0].tracks[0].transitions[0].incomingClipId = "audio-1";
        QVERIFY(hasCode(validateProject(crossTrack), ErrorCode::NotFound));

        // 6. Self-transition (outgoing == incoming) rejected.
        Project selfRef = p;
        selfRef.sequences[0].tracks[0].transitions[0].incomingClipId = "clip-1";
        QVERIFY(hasCode(validateProject(selfRef), ErrorCode::InvariantViolation));
    }

    void detectsOverlapAndMissingReferences() {
        Project p = makeValidProject();
        p.sequences[0].tracks[0].clips[1].timelineStart = RationalTime{20000, 24000};
        const ValidationReport overlapReport = validateProject(p);
        QVERIFY(!overlapReport.isValid());
        bool foundOverlap = false;
        for (const auto &issue : overlapReport.issues) {
            if (issue.code == ErrorCode::Overlap) {
                foundOverlap = true;
            }
        }
        QVERIFY(foundOverlap);

        Project p2 = makeValidProject();
        p2.sequences[0].tracks[0].clips[0].mediaRef = MediaRef::forAsset("missing-asset");
        const ValidationReport refReport = validateProject(p2);
        QVERIFY(!refReport.isValid());
    }

    void detectsNestedSequenceCycle() {
        Project p = makeValidProject();
        Sequence nested;
        nested.id = "seq-nested";
        nested.name = "Nested";
        nested.frameRate = RationalRate{24000, 1001};

        Track nv;
        nv.id = "nv1";
        nv.kind = TrackKind::Video;
        Clip refBack;
        refBack.id = "ref-back";
        refBack.mediaRef = MediaRef::forSequence("seq-1");
        refBack.sourceRange = TimeRange{RationalTime{0, 24000}, RationalTime{24024, 24000}};
        refBack.timelineStart = RationalTime{0, 24000};
        nv.clips.push_back(refBack);
        nested.tracks.push_back(nv);
        p.sequences.push_back(nested);

        // No cycle yet: seq-nested -> seq-1.
        QVERIFY(!hasSequenceCycle(p));

        // Now point seq-1 -> seq-nested to create a cycle.
        Clip refForward;
        refForward.id = "ref-fwd";
        refForward.mediaRef = MediaRef::forSequence("seq-nested");
        refForward.sourceRange = TimeRange{RationalTime{0, 24000}, RationalTime{24024, 24000}};
        refForward.timelineStart = RationalTime{80000, 24000};
        p.sequences[0].tracks[0].clips.push_back(refForward);
        QVERIFY(hasSequenceCycle(p));
        QVERIFY(!validateProject(p).isValid());
    }

    void snapshotStructuralSharingReusesCleanTracks() {
        Project p = makeValidProject();
        auto snap1 = buildSequenceSnapshot(p.sequences[0], 1);
        QCOMPARE(snap1->tracks.size(), size_t{2});

        // Mutate only track-v1 and publish revision 2 with dirty list.
        p.sequences[0].tracks[0].clips[0].audioGainDb = -3.0;
        auto snap2 = buildSequenceSnapshot(p.sequences[0], 2, snap1, {"track-v1"});

        QVERIFY(snap2->tracks[0] != snap1->tracks[0]);  // Dirty track rebuilt.
        QVERIFY(snap2->tracks[1] == snap1->tracks[1]);  // Unchanged track pointer shared.
        QCOMPARE(snap1->tracks[0]->clips[0].audioGainDb, 0.0);  // Prior snapshot untouched.
        QCOMPARE(snap2->tracks[0]->clips[0].audioGainDb, -3.0);
    }
};

QTEST_MAIN(TestTimeline)
#include "test_timeline.moc"
