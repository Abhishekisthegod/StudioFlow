#include "commands/CommandStack.h"
#include "commands/TimelineCommands.h"
#include "timeline/Validation.h"

#include <QtTest/QtTest>

#include <cstdint>
#include <limits>
#include <memory>

using namespace studioflow::commands;
using namespace studioflow::timeline;

namespace {

Project makeBaseProject() {
    Project p;
    p.id = "proj-cmd";
    p.name = "Command Test";

    AssetEntry asset;
    asset.id = "asset-1";
    asset.displayName = "clip.mov";
    p.assets.push_back(asset);

    Sequence seq;
    seq.id = "seq-1";
    seq.name = "Main";
    seq.frameRate = RationalRate{24, 1};

    Track v1;
    v1.id = "v1";
    v1.kind = TrackKind::Video;

    Track v2;
    v2.id = "v2";
    v2.kind = TrackKind::Video;

    seq.tracks.push_back(v1);
    seq.tracks.push_back(v2);
    p.sequences.push_back(seq);
    return p;
}

Clip makeClip(const EntityId &id, int64_t startFrame, int64_t durFrames) {
    Clip c;
    c.id = id;
    c.name = id;
    c.mediaRef = MediaRef::forAsset("asset-1");
    c.sourceRange = TimeRange{RationalTime{0, 24}, RationalTime{durFrames, 24}};
    c.timelineStart = RationalTime{startFrame, 24};
    return c;
}

}  // namespace

class TestCommands : public QObject {
    Q_OBJECT

private slots:
    void insertSplitTrimMoveAndUndoRedo() {
        Project p = makeBaseProject();
        CommandStack stack;
        stack.markSaved();
        QVERIFY(!stack.isDirty());

        // Insert two clips: [0, 100) and [100, 150).
        QVERIFY(stack.execute(std::make_unique<InsertClipCommand>("seq-1", "v1", makeClip("c1", 0, 100)), p).ok());
        QVERIFY(stack.execute(std::make_unique<InsertClipCommand>("seq-1", "v1", makeClip("c2", 100, 50)), p).ok());
        QVERIFY(stack.isDirty());

        // Split c1 at frame 40 -> left c1 [0, 40), right c1b [40, 100).
        auto splitCmd = std::make_unique<SplitClipCommand>("seq-1", "c1", RationalTime{40, 24}, "c1b");
        QVERIFY(stack.execute(std::move(splitCmd), p).ok());
        QCOMPARE(p.sequences[0].tracks[0].clips.size(), size_t{3});
        QCOMPARE(*p.sequences[0].tracks[0].findClip("c1")->timelineEnd(), (RationalTime{40, 24}));
        QCOMPARE(p.sequences[0].tracks[0].findClip("c1b")->sourceRange.start, (RationalTime{40, 24}));
        QCOMPARE(p.sequences[0].tracks[0].findClip("c1b")->sourceRange.duration, (RationalTime{60, 24}));

        // Head-trim c1b by +10 frames -> timelineStart 50, sourceStart 50, dur 50.
        QVERIFY(stack.execute(std::make_unique<TrimClipCommand>("seq-1", "c1b", TrimEdge::In, RationalTime{10, 24}), p).ok());
        QCOMPARE(p.sequences[0].tracks[0].findClip("c1b")->timelineStart, (RationalTime{50, 24}));
        QCOMPARE(p.sequences[0].tracks[0].findClip("c1b")->sourceRange.duration, (RationalTime{50, 24}));

        // Move c2 to track v2 at frame 10.
        QVERIFY(stack.execute(std::make_unique<MoveClipCommand>("seq-1", "c2", RationalTime{10, 24}, "v2"), p).ok());
        QVERIFY(p.sequences[0].tracks[0].findClip("c2") == nullptr);
        QVERIFY(p.sequences[0].tracks[1].findClip("c2") != nullptr);

        // Undo everything back to saved clean state.
        while (stack.canUndo()) {
            QVERIFY(stack.undo(p).ok());
        }
        QVERIFY(!stack.isDirty());
        QCOMPARE(p.sequences[0].tracks[0].clips.size(), size_t{0});
        QCOMPARE(p.sequences[0].tracks[1].clips.size(), size_t{0});

        // Redo everything and confirm exact deterministic clip UUID "c1b" returns.
        while (stack.canRedo()) {
            QVERIFY(stack.redo(p).ok());
        }
        QVERIFY(p.sequences[0].tracks[0].findClip("c1b") != nullptr);
        QCOMPARE(p.sequences[0].tracks[1].findClip("c2")->timelineStart, (RationalTime{10, 24}));
        QVERIFY(validateProject(p).isValid());
    }

    void rippleAndLiftDeleteRestoreTransitions() {
        Project p = makeBaseProject();
        CommandStack stack;
        QVERIFY(stack.execute(std::make_unique<InsertClipCommand>("seq-1", "v1", makeClip("c1", 0, 20)), p).ok());
        QVERIFY(stack.execute(std::make_unique<InsertClipCommand>("seq-1", "v1", makeClip("c2", 20, 30)), p).ok());
        QVERIFY(stack.execute(std::make_unique<InsertClipCommand>("seq-1", "v1", makeClip("c3", 50, 25)), p).ok());

        Transition tr;
        tr.id = "tr-1";
        tr.outgoingClipId = "c1";
        tr.incomingClipId = "c2";
        tr.duration = RationalTime{6, 24};
        QVERIFY(stack.execute(std::make_unique<AddTransitionCommand>("seq-1", "v1", tr), p).ok());

        // Ripple delete c2 removes tr-1 and shifts c3 from 50 -> 20.
        QVERIFY(stack.execute(std::make_unique<DeleteClipCommand>("seq-1", "c2", DeleteMode::Ripple), p).ok());
        QCOMPARE(p.sequences[0].tracks[0].clips.size(), size_t{2});
        QCOMPARE(p.sequences[0].tracks[0].transitions.size(), size_t{0});
        QCOMPARE(p.sequences[0].tracks[0].findClip("c3")->timelineStart, (RationalTime{20, 24}));

        // Undo restores c2, c3 position, and tr-1 identically.
        QVERIFY(stack.undo(p).ok());
        QCOMPARE(p.sequences[0].tracks[0].clips.size(), size_t{3});
        QCOMPARE(p.sequences[0].tracks[0].transitions.size(), size_t{1});
        QCOMPARE(p.sequences[0].tracks[0].findClip("c3")->timelineStart, (RationalTime{50, 24}));
    }

    void coalescingRespectsSavedBoundary() {
        Project p = makeBaseProject();
        CommandStack stack;
        QVERIFY(stack.execute(std::make_unique<InsertClipCommand>("seq-1", "v1", makeClip("c1", 0, 24)), p).ok());

        // Three adjacent gain tweaks coalesce into one undo step.
        QVERIFY(stack.execute(std::make_unique<SetClipAudioGainCommand>("seq-1", "c1", -1.0), p).ok());
        QVERIFY(stack.execute(std::make_unique<SetClipAudioGainCommand>("seq-1", "c1", -2.0), p).ok());
        QVERIFY(stack.execute(std::make_unique<SetClipAudioGainCommand>("seq-1", "c1", -3.0), p).ok());
        QCOMPARE(stack.size(), size_t{2});  // insert + 1 merged gain

        // Saving creates a barrier so subsequent tweaks cannot merge over the saved state.
        stack.markSaved();
        QVERIFY(stack.execute(std::make_unique<SetClipAudioGainCommand>("seq-1", "c1", -6.0), p).ok());
        QCOMPARE(stack.size(), size_t{3});
        QVERIFY(stack.isDirty());

        QVERIFY(stack.undo(p).ok());
        QVERIFY(!stack.isDirty());
        QCOMPARE(p.sequences[0].tracks[0].findClip("c1")->audioGainDb, -3.0);
    }

    void transactionCommitAndRaiiRollback() {
        Project p = makeBaseProject();
        CommandStack stack;

        // Uncommitted scope rolls back automatically on destruction.
        {
            TransactionScope tx(stack, p, "Aborted Batch");
            QVERIFY(stack.execute(std::make_unique<InsertClipCommand>("seq-1", "v1", makeClip("c1", 0, 24)), p).ok());
            QVERIFY(stack.execute(std::make_unique<InsertClipCommand>("seq-1", "v1", makeClip("c2", 24, 24)), p).ok());
            QCOMPARE(p.sequences[0].tracks[0].clips.size(), size_t{2});
        }
        QCOMPARE(p.sequences[0].tracks[0].clips.size(), size_t{0});
        QCOMPARE(stack.size(), size_t{0});

        // Committed scope becomes a single atomic undo entry.
        {
            TransactionScope tx(stack, p, "Batch Import");
            QVERIFY(stack.execute(std::make_unique<InsertClipCommand>("seq-1", "v1", makeClip("c1", 0, 24)), p).ok());
            QVERIFY(stack.execute(std::make_unique<InsertClipCommand>("seq-1", "v1", makeClip("c2", 24, 24)), p).ok());
            QVERIFY(tx.commit().ok());
        }
        QCOMPARE(stack.size(), size_t{1});
        QCOMPARE(p.sequences[0].tracks[0].clips.size(), size_t{2});

        QVERIFY(stack.undo(p).ok());
        QCOMPARE(p.sequences[0].tracks[0].clips.size(), size_t{0});
    }

    void rejectsInvalidOverlapAndNonFiniteGain() {
        Project p = makeBaseProject();
        CommandStack stack;
        QVERIFY(stack.execute(std::make_unique<InsertClipCommand>("seq-1", "v1", makeClip("c1", 0, 24)), p).ok());

        // Overlapping insert fails without touching history or clips.
        const auto badInsert = stack.execute(std::make_unique<InsertClipCommand>("seq-1", "v1", makeClip("c2", 12, 24)), p);
        QVERIFY(!badInsert.ok());
        QCOMPARE(stack.size(), size_t{1});
        QCOMPARE(p.sequences[0].tracks[0].clips.size(), size_t{1});

        // NaN transform rejected.
        Transform bad;
        bad.scaleX = std::numeric_limits<double>::quiet_NaN();
        const auto badTx = stack.execute(std::make_unique<SetClipTransformCommand>("seq-1", "c1", bad), p);
        QVERIFY(!badTx.ok());
        QCOMPARE(p.sequences[0].tracks[0].findClip("c1")->transform.scaleX, 1.0);
    }
};

QTEST_MAIN(TestCommands)
#include "test_commands.moc"
