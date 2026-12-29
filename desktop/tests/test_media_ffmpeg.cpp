#include "media/AssetRegistry.h"
#include "media/ImportPipeline.h"
#include "media/MediaCache.h"
#include "media/PathUtils.h"
#include "media/RelinkService.h"
#include "media/WaveformFormat.h"
#include "media/ffmpeg/FFmpegProber.h"
#include "media/ffmpeg/FFmpegThumbnailer.h"
#include "media/ffmpeg/FFmpegWaveformer.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <stop_token>
#include <string>

using namespace studioflow::media;
using namespace studioflow::media::ffmpeg;

namespace {

std::string toStdUtf8(const QString &s) {
    const QByteArray b = s.toUtf8();
    return std::string(b.constData(), static_cast<size_t>(b.size()));
}

QString resolveFfmpegBin() {
    const QString env = qEnvironmentVariable("STUDIOFLOW_FFMPEG_BIN");
    if (!env.isEmpty() && QFileInfo::exists(env)) {
        return env;
    }
    const QString ffmpegDir = qEnvironmentVariable("FFMPEG_DIR");
    if (!ffmpegDir.isEmpty()) {
        const QString candidate = QDir(ffmpegDir).filePath(QStringLiteral("bin/ffmpeg.exe"));
        if (QFileInfo::exists(candidate)) {
            return candidate;
        }
    }
    return QStringLiteral("ffmpeg");
}

bool runFfmpeg(const QString &ffmpegBin, const QStringList &args, QString *stderrOut = nullptr) {
    QProcess proc;
    proc.setProcessChannelMode(QProcess::SeparateChannels);
    proc.start(ffmpegBin, args);
    if (!proc.waitForStarted(10'000)) {
        if (stderrOut != nullptr) {
            *stderrOut = QStringLiteral("Failed to start ffmpeg: %1").arg(proc.errorString());
        }
        return false;
    }
    if (!proc.waitForFinished(30'000)) {
        proc.kill();
        proc.waitForFinished(3'000);
        if (stderrOut != nullptr) {
            *stderrOut = QStringLiteral("Timed out running ffmpeg.");
        }
        return false;
    }
    if (stderrOut != nullptr) {
        *stderrOut = QString::fromUtf8(proc.readAllStandardError());
    }
    return proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0;
}

}  // namespace

class TestMediaFfmpeg : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        m_ffmpegBin = resolveFfmpegBin();
        QVERIFY2(m_tempDir.isValid(), "Failed to create QTemporaryDir.");
        QString err;
        QVERIFY2(
            runFfmpeg(m_ffmpegBin, {QStringLiteral("-version")}, &err),
            qPrintable(QStringLiteral("ffmpeg binary not runnable (%1): %2").arg(m_ffmpegBin, err))
        );

        m_mp4Path = m_tempDir.filePath(QStringLiteral("cfr_24.mp4"));
        m_mp4NtscPath = m_tempDir.filePath(QStringLiteral("cfr_ntsc.mp4"));
        m_movPath = m_tempDir.filePath(QStringLiteral("clip.mov"));
        m_mkvPath = m_tempDir.filePath(QStringLiteral("clip.mkv"));
        m_wavPath = m_tempDir.filePath(QStringLiteral("sine_48k.wav"));
        m_mp3Path = m_tempDir.filePath(QStringLiteral("sine_48k.mp3"));
        m_videoOnlyPath = m_tempDir.filePath(QStringLiteral("video_only.mp4"));
        m_vfrPath = m_tempDir.filePath(QStringLiteral("vfr.mkv"));
        m_sarBasePath = m_tempDir.filePath(QStringLiteral("sar_base.mp4"));
        m_rotSarPath = m_tempDir.filePath(QStringLiteral("rotated_sar.mp4"));
        m_longWavPath = m_tempDir.filePath(QStringLiteral("long_15s.wav"));

        auto gen = [&](const QStringList &args, const char *label) {
            QString stderrText;
            const bool ok = runFfmpeg(m_ffmpegBin, args, &stderrText);
            QVERIFY2(
                ok,
                qPrintable(QStringLiteral("Fixture '%1' failed:\n%2").arg(QLatin1String(label), stderrText))
            );
        };

        // 1. CFR 24 fps MP4 (video + stereo 48 kHz AAC)
        gen({
            QStringLiteral("-y"), QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error"),
            QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("testsrc2=size=320x180:rate=24:duration=2"),
            QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("sine=frequency=1000:sample_rate=48000:duration=2"),
            QStringLiteral("-c:v"), QStringLiteral("mpeg4"), QStringLiteral("-q:v"), QStringLiteral("5"),
            QStringLiteral("-vf"), QStringLiteral("format=yuv420p,setparams=color_primaries=bt709:color_trc=bt709:colorspace=bt709:range=tv"),
            QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
            QStringLiteral("-color_primaries"), QStringLiteral("bt709"),
            QStringLiteral("-color_trc"), QStringLiteral("bt709"),
            QStringLiteral("-colorspace"), QStringLiteral("bt709"),
            QStringLiteral("-color_range"), QStringLiteral("tv"),
            QStringLiteral("-movflags"), QStringLiteral("+write_colr"),
            QStringLiteral("-c:a"), QStringLiteral("aac"), QStringLiteral("-ac"), QStringLiteral("2"),
            QStringLiteral("-b:a"), QStringLiteral("128k"),
            m_mp4Path
        }, "cfr_24.mp4");

        // 2. Fractional CFR 30000/1001 MP4 (video-only)
        gen({
            QStringLiteral("-y"), QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error"),
            QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("testsrc2=size=320x180:rate=30000/1001:duration=1"),
            QStringLiteral("-c:v"), QStringLiteral("mpeg4"), QStringLiteral("-q:v"), QStringLiteral("5"),
            QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
            m_mp4NtscPath
        }, "cfr_ntsc.mp4");

        // 3. MOV container
        gen({
            QStringLiteral("-y"), QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error"),
            QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("testsrc2=size=320x180:rate=24:duration=1"),
            QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("sine=frequency=440:sample_rate=48000:duration=1"),
            QStringLiteral("-c:v"), QStringLiteral("mpeg4"), QStringLiteral("-q:v"), QStringLiteral("5"),
            QStringLiteral("-c:a"), QStringLiteral("pcm_s16le"), QStringLiteral("-ac"), QStringLiteral("2"),
            m_movPath
        }, "clip.mov");

        // 4. MKV container
        gen({
            QStringLiteral("-y"), QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error"),
            QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("testsrc2=size=320x180:rate=25:duration=1"),
            QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("sine=frequency=660:sample_rate=48000:duration=1"),
            QStringLiteral("-c:v"), QStringLiteral("mpeg4"), QStringLiteral("-q:v"), QStringLiteral("5"),
            QStringLiteral("-c:a"), QStringLiteral("aac"), QStringLiteral("-ac"), QStringLiteral("2"),
            m_mkvPath
        }, "clip.mkv");

        // 5. WAV audio-only (48 kHz stereo PCM, 1 kHz sine scaled from lavfi default 0.125 to 0.80 peak on both channels)
        gen({
            QStringLiteral("-y"), QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error"),
            QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("sine=frequency=1000:sample_rate=48000:duration=2"),
            QStringLiteral("-af"), QStringLiteral("pan=stereo|c0=6.4*c0|c1=6.4*c0"),
            QStringLiteral("-c:a"), QStringLiteral("pcm_s16le"),
            m_wavPath
        }, "sine_48k.wav");

        // 6. MP3 audio-only (uses libmp3lame verified in LGPL buildconf)
        gen({
            QStringLiteral("-y"), QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error"),
            QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("sine=frequency=1000:sample_rate=48000:duration=1"),
            QStringLiteral("-c:a"), QStringLiteral("libmp3lame"), QStringLiteral("-b:a"), QStringLiteral("128k"),
            QStringLiteral("-ac"), QStringLiteral("2"),
            m_mp3Path
        }, "sine_48k.mp3");

        // 7. Video-only MP4
        gen({
            QStringLiteral("-y"), QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error"),
            QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("testsrc2=size=320x180:rate=24:duration=1"),
            QStringLiteral("-an"),
            QStringLiteral("-c:v"), QStringLiteral("mpeg4"), QStringLiteral("-q:v"), QStringLiteral("5"),
            m_videoOnlyPath
        }, "video_only.mp4");

        // 8. VFR MKV (keeps frames 0,1,2 and drops 3,4 of every 5 frames -> deltas 1,1,3 frames)
        gen({
            QStringLiteral("-y"), QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error"),
            QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("testsrc2=size=160x120:rate=24:duration=2"),
            QStringLiteral("-vf"), QStringLiteral("select=not(between(mod(n\\,5)\\,3\\,4))"),
            QStringLiteral("-fps_mode"), QStringLiteral("passthrough"),
            QStringLiteral("-c:v"), QStringLiteral("mpeg4"), QStringLiteral("-q:v"), QStringLiteral("6"),
            m_vfrPath
        }, "vfr.mkv");

        // 9. Rotation (90 deg CW via -display_rotation:v:0 -90 CCW) + non-square SAR (4:3)
        gen({
            QStringLiteral("-y"), QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error"),
            QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("testsrc2=size=320x180:rate=24:duration=1"),
            QStringLiteral("-vf"), QStringLiteral("setsar=4/3"),
            QStringLiteral("-c:v"), QStringLiteral("mpeg4"), QStringLiteral("-q:v"), QStringLiteral("5"),
            m_sarBasePath
        }, "sar_base.mp4");
        gen({
            QStringLiteral("-y"), QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error"),
            QStringLiteral("-noautorotate"),
            QStringLiteral("-display_rotation:v:0"), QStringLiteral("-90"),
            QStringLiteral("-i"), m_sarBasePath,
            QStringLiteral("-c"), QStringLiteral("copy"),
            m_rotSarPath
        }, "rotated_sar.mp4");

        // 10. Longer 15 s WAV for mid-waveform cancellation testing
        gen({
            QStringLiteral("-y"), QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error"),
            QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("sine=frequency=440:sample_rate=48000:duration=15"),
            QStringLiteral("-c:a"), QStringLiteral("pcm_s16le"), QStringLiteral("-ac"), QStringLiteral("2"),
            m_longWavPath
        }, "long_15s.wav");
    }

    void probeContainersAndMetadata() {
        FFmpegProber prober;
        CancelToken cancel;

        // MP4 (CFR 24/1 + stereo 48 kHz AAC)
        {
            const auto res = prober.probe(toStdUtf8(m_mp4Path), cancel);
            QVERIFY2(res.ok(), res.error ? res.error->message.c_str() : "probe failed");
            const auto &m = *res.value;
            QCOMPARE(m.container, ContainerKind::Mp4);
            QVERIFY(m.hasVideo());
            QVERIFY(m.hasAudio());
            QVERIFY(m.duration.has_value());
            const double durSec = static_cast<double>(m.duration->value) / static_cast<double>(m.duration->timescale);
            QVERIFY2(durSec >= 1.8 && durSec <= 2.2, qPrintable(QString::number(durSec)));

            const auto &v = m.videoStreams.front();
            QCOMPARE(v.width, 320);
            QCOMPARE(v.height, 180);
            QCOMPARE(v.avgFrameRate, (RationalRate{24, 1}));
            QCOMPARE(v.rotationDeg, 0);
            QCOMPARE(v.pixelFormat, std::string("yuv420p"));
            QVERIFY(!v.isVfr);
            QCOMPARE(v.colorPrimaries, std::string("bt709"));
            QCOMPARE(v.colorTransfer, std::string("bt709"));
            QCOMPARE(v.colorMatrix, std::string("bt709"));

            const auto &a = m.audioStreams.front();
            QCOMPARE(a.sampleRate, 48000);
            QCOMPARE(a.channels, 2);
            QVERIFY(!a.channelLayout.empty());
        }

        // Fractional CFR 30000/1001
        {
            const auto res = prober.probe(toStdUtf8(m_mp4NtscPath), cancel);
            QVERIFY2(res.ok(), res.error ? res.error->message.c_str() : "ntsc probe failed");
            const auto &v = res.value->videoStreams.front();
            const double avgFps = static_cast<double>(v.avgFrameRate.num) / static_cast<double>(v.avgFrameRate.den);
            QVERIFY2(std::abs(avgFps - (30000.0 / 1001.0)) < 0.1, qPrintable(QString::number(avgFps)));
            QVERIFY(!v.isVfr);
        }

        // MOV
        {
            const auto res = prober.probe(toStdUtf8(m_movPath), cancel);
            QVERIFY2(res.ok(), res.error ? res.error->message.c_str() : "mov probe failed");
            QCOMPARE(res.value->container, ContainerKind::Mov);
            QVERIFY(res.value->hasVideo());
            QVERIFY(res.value->hasAudio());
        }

        // MKV
        {
            const auto res = prober.probe(toStdUtf8(m_mkvPath), cancel);
            QVERIFY2(res.ok(), res.error ? res.error->message.c_str() : "mkv probe failed");
            QCOMPARE(res.value->container, ContainerKind::Mkv);
            QVERIFY(res.value->hasVideo());
            QVERIFY(res.value->hasAudio());
        }

        // WAV (audio-only)
        {
            const auto res = prober.probe(toStdUtf8(m_wavPath), cancel);
            QVERIFY2(res.ok(), res.error ? res.error->message.c_str() : "wav probe failed");
            QCOMPARE(res.value->container, ContainerKind::Wav);
            QVERIFY(!res.value->hasVideo());
            QVERIFY(res.value->hasAudio());
            QCOMPARE(res.value->audioStreams.front().sampleRate, 48000);
            QCOMPARE(res.value->audioStreams.front().channels, 2);
        }

        // MP3 (audio-only)
        {
            const auto res = prober.probe(toStdUtf8(m_mp3Path), cancel);
            QVERIFY2(res.ok(), res.error ? res.error->message.c_str() : "mp3 probe failed");
            QCOMPARE(res.value->container, ContainerKind::Mp3);
            QVERIFY(!res.value->hasVideo());
            QVERIFY(res.value->hasAudio());
        }
    }

    void detectsVfrMedia() {
        FFmpegProber prober;
        CancelToken cancel;
        const auto res = prober.probe(toStdUtf8(m_vfrPath), cancel);
        QVERIFY2(res.ok(), res.error ? res.error->message.c_str() : "vfr probe failed");
        QVERIFY(res.value->hasVideo());
        QVERIFY2(res.value->videoStreams.front().isVfr, "Expected variable-frame-rate MKV to set isVfr=true");
    }

    void extractsRotationSarAndRotatesThumbnail() {
        FFmpegProber prober;
        FFmpegThumbnailer thumb;
        CancelToken cancel;

        const auto probeRes = prober.probe(toStdUtf8(m_rotSarPath), cancel);
        QVERIFY2(probeRes.ok(), probeRes.error ? probeRes.error->message.c_str() : "rot/sar probe failed");
        const auto &v = probeRes.value->videoStreams.front();
        QCOMPARE(v.rotationDeg, 90);
        QCOMPARE(v.sar, (RationalRate{4, 3}));

        const auto thumbRes = thumb.generate(toStdUtf8(m_rotSarPath), std::nullopt, 180, cancel);
        QVERIFY2(thumbRes.ok(), thumbRes.error ? thumbRes.error->message.c_str() : "rot thumb failed");
        QVERIFY(thumbRes.value->isValid());
        QVERIFY2(
            thumbRes.value->height > thumbRes.value->width,
            qPrintable(QStringLiteral("Expected rotated thumbnail height > width, got %1x%2")
                .arg(thumbRes.value->width)
                .arg(thumbRes.value->height))
        );
    }

    void audioOnlyAndVideoOnlyEdgeCases() {
        FFmpegProber prober;
        FFmpegThumbnailer thumb;
        FFmpegWaveformer wave;
        CancelToken cancel;

        const auto voProbe = prober.probe(toStdUtf8(m_videoOnlyPath), cancel);
        QVERIFY(voProbe.ok());
        QVERIFY(voProbe.value->hasVideo());
        QVERIFY(!voProbe.value->hasAudio());

        // Thumbnail on audio-only fails cleanly.
        const auto badThumb = thumb.generate(toStdUtf8(m_wavPath), std::nullopt, 180, cancel);
        QVERIFY(!badThumb.ok());
        QCOMPARE(badThumb.error->code, ErrorCode::InvalidArgument);

        // Waveform on video-only fails cleanly.
        const QString unusedSfpk = m_tempDir.filePath(QStringLiteral("should_not_exist.sfpk"));
        const auto badWave = wave.generateToFile(toStdUtf8(m_videoOnlyPath), 0, unusedSfpk, cancel);
        QVERIFY(!badWave.ok());
        QCOMPARE(badWave.error->code, ErrorCode::InvalidArgument);
        QVERIFY(!QFileInfo::exists(unusedSfpk));

        // Invalid targetMaxHeight rejected.
        const auto badSize = thumb.generate(toStdUtf8(m_mp4Path), std::nullopt, 4, cancel);
        QVERIFY(!badSize.ok());
        QCOMPARE(badSize.error->code, ErrorCode::InvalidArgument);
    }

    void generatesThumbnailAndWaveform() {
        FFmpegThumbnailer thumb;
        FFmpegWaveformer wave;
        CancelToken cancel;

        // Thumbnail must be non-empty and not all-black.
        const auto tRes = thumb.generate(toStdUtf8(m_mp4Path), std::nullopt, 180, cancel);
        QVERIFY2(tRes.ok(), tRes.error ? tRes.error->message.c_str() : "thumb failed");
        const auto &img = *tRes.value;
        QVERIFY(img.isValid());
        QCOMPARE(img.format, PixelFormat::Rgba8);
        QCOMPARE(img.width, 180);
        QVERIFY(img.height > 80 && img.height <= 120);

        uint64_t lumaSum = 0;
        const size_t pixelCount = static_cast<size_t>(img.width) * static_cast<size_t>(img.height);
        for (size_t i = 0; i < pixelCount; ++i) {
            lumaSum += img.pixels[i * 4U] + img.pixels[i * 4U + 1U] + img.pixels[i * 4U + 2U];
        }
        QVERIFY2(lumaSum > pixelCount * 30U, "Generated thumbnail appears unexpectedly black.");

        // Waveform .sfpk generation and round-trip decode + CRC-32 validation.
        const QString sfpkPath = m_tempDir.filePath(QStringLiteral("sine_48k.sfpk"));
        float lastProgress = -1.0f;
        bool monotonic = true;
        const auto wRes = wave.generateToFile(
            toStdUtf8(m_wavPath),
            0,
            sfpkPath,
            cancel,
            [&](float p) {
                if (p < lastProgress) {
                    monotonic = false;
                }
                lastProgress = p;
            }
        );
        QVERIFY2(wRes.ok(), wRes.error ? wRes.error->message.c_str() : "wave failed");
        QVERIFY(monotonic);
        QCOMPARE(lastProgress, 1.0f);
        QCOMPARE(wRes.value->sampleRate, uint32_t{48000});
        QCOMPARE(wRes.value->channels, uint32_t{2});
        QVERIFY(wRes.value->totalFrames >= 90'000ULL);
        QCOMPARE(wRes.value->numLevels, uint32_t{4});

        const auto decoded = readWaveformSfpkFile(sfpkPath);
        QVERIFY2(decoded.ok(), decoded.error ? decoded.error->message.c_str() : "sfpk decode failed");
        int16_t maxAbsPeak = 0;
        for (const auto &pk : decoded.value->levels.front().peaks) {
            const int32_t a = std::abs(static_cast<int32_t>(pk.minVal));
            const int32_t b = std::abs(static_cast<int32_t>(pk.maxVal));
            maxAbsPeak = std::max<int16_t>(maxAbsPeak, static_cast<int16_t>(std::max(a, b)));
        }
        // 1 kHz sine at 0.80 amplitude -> ~26214 peak (allow small resampling/rounding tolerance).
        QVERIFY2(maxAbsPeak >= 24000 && maxAbsPeak <= 28000, qPrintable(QString::number(maxAbsPeak)));
    }

    void rejectsMalformedAndUnsupportedFiles() {
        FFmpegProber prober;
        CancelToken cancel;

        // Zero-byte file
        const QString zeroPath = m_tempDir.filePath(QStringLiteral("empty.mp4"));
        {
            QFile f(zeroPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
        }
        const auto zeroRes = prober.probe(toStdUtf8(zeroPath), cancel);
        QVERIFY(!zeroRes.ok());

        // Disguised text file with .mp4 extension
        const QString txtMp4Path = m_tempDir.filePath(QStringLiteral("fake.mp4"));
        {
            QFile f(txtMp4Path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("this is definitely not an mp4 video file\n");
        }
        const auto fakeRes = prober.probe(toStdUtf8(txtMp4Path), cancel);
        QVERIFY(!fakeRes.ok());

        // Truncated MP4 (first 128 bytes of valid file)
        const QString truncPath = m_tempDir.filePath(QStringLiteral("truncated.mp4"));
        {
            QFile src(m_mp4Path);
            QVERIFY(src.open(QIODevice::ReadOnly));
            const QByteArray prefix = src.read(128);
            QFile dst(truncPath);
            QVERIFY(dst.open(QIODevice::WriteOnly));
            dst.write(prefix);
        }
        const auto truncRes = prober.probe(toStdUtf8(truncPath), cancel);
        QVERIFY(!truncRes.ok());

        // Missing file
        const auto missRes = prober.probe(toStdUtf8(m_tempDir.filePath(QStringLiteral("missing.mp4"))), cancel);
        QVERIFY(!missRes.ok());
        QCOMPARE(missRes.error->code, ErrorCode::MediaOffline);
    }

    void unicodeAndWindowsLongPaths() {
        FFmpegProber prober;
        FFmpegThumbnailer thumb;
        FFmpegWaveformer wave;
        CancelToken cancel;

        // Unicode filename: é_日本語_clip.mp4
        const QString unicodePath = m_tempDir.filePath(QStringLiteral("\u00E9_\u65E5\u672C\u8A9E_clip.mp4"));
        QVERIFY(QFile::copy(m_mp4Path, unicodePath));
        const auto uProbe = prober.probe(toStdUtf8(unicodePath), cancel);
        QVERIFY2(uProbe.ok(), uProbe.error ? uProbe.error->message.c_str() : "unicode probe failed");
        const auto uThumb = thumb.generate(toStdUtf8(unicodePath), std::nullopt, 128, cancel);
        QVERIFY2(uThumb.ok(), uThumb.error ? uThumb.error->message.c_str() : "unicode thumb failed");
        const QString uSfpk = m_tempDir.filePath(QStringLiteral("\u00E9_\u65E5\u672C\u8A9E_clip.sfpk"));
        const auto uWave = wave.generateToFile(toStdUtf8(unicodePath), 1, uSfpk, cancel);
        QVERIFY2(uWave.ok(), uWave.error ? uWave.error->message.c_str() : "unicode wave failed");

#ifdef Q_OS_WIN
        // Nested directory path exceeding Windows MAX_PATH (260 chars).
        QString longDir = m_tempDir.path();
        while (longDir.size() < 260) {
            longDir += QStringLiteral("/long_media_segment_0123456789abcdef");
        }
        const QString longDirNative = toWinLongPath(toStdUtf8(longDir));
        QVERIFY2(QDir().mkpath(longDirNative), qPrintable(QStringLiteral("mkpath failed: %1").arg(longDirNative)));
        const QString longFile = longDir + QStringLiteral("/clip.mp4");
        QVERIFY2(longFile.size() > 265, qPrintable(QString::number(longFile.size())));
        const QString longFileNative = toWinLongPath(toStdUtf8(longFile));
        QVERIFY2(QFile::copy(m_mp4Path, longFileNative), qPrintable(QStringLiteral("copy failed: %1").arg(longFileNative)));

        const auto lProbe = prober.probe(toStdUtf8(longFile), cancel);
        QVERIFY2(lProbe.ok(), lProbe.error ? lProbe.error->message.c_str() : "long path probe failed");
        const auto lThumb = thumb.generate(toStdUtf8(longFile), std::nullopt, 128, cancel);
        QVERIFY2(lThumb.ok(), lThumb.error ? lThumb.error->message.c_str() : "long path thumb failed");
#endif
    }

    void cancellationAndTimeout() {
        FFmpegProber prober;
        FFmpegWaveformer wave;

        // Pre-cancelled token
        {
            std::stop_source src;
            src.request_stop();
            CancelToken cancel{src.get_token(), {}};
            const auto res = prober.probe(toStdUtf8(m_mp4Path), cancel);
            QVERIFY(!res.ok());
            QCOMPARE(res.error->code, ErrorCode::Cancelled);
        }

        // Expired deadline
        {
            CancelToken cancel{{}, std::chrono::steady_clock::now() - std::chrono::milliseconds(1)};
            const auto res = prober.probe(toStdUtf8(m_mp4Path), cancel);
            QVERIFY(!res.ok());
            QCOMPARE(res.error->code, ErrorCode::ProbeFailed);
        }

        // Mid-waveform cancellation leaves no partial .sfpk file.
        {
            std::stop_source src;
            CancelToken cancel{src.get_token(), {}};
            const QString outSfpk = m_tempDir.filePath(QStringLiteral("cancelled_wave.sfpk"));
            const auto res = wave.generateToFile(
                toStdUtf8(m_longWavPath),
                0,
                outSfpk,
                cancel,
                [&](float p) {
                    if (p >= 0.02f) {
                        src.request_stop();
                    }
                }
            );
            QVERIFY(!res.ok());
            QCOMPARE(res.error->code, ErrorCode::Cancelled);
            QVERIFY2(!QFileInfo::exists(outSfpk), "Partial .sfpk file must not exist after cancellation.");
        }
    }

    void endToEndPipelineDuplicatesMissingAndModified() {
        AssetRegistry registry;
        MediaCacheConfig cacheCfg;
        cacheCfg.rootDir = m_tempDir.filePath(QStringLiteral("cache"));
        MediaCache cache(cacheCfg);
        QVERIFY(cache.ensureDirectories().ok());

        auto prober = std::make_shared<FFmpegProber>();
        auto thumb = std::make_shared<FFmpegThumbnailer>();
        auto wave = std::make_shared<FFmpegWaveformer>();

        ImportPipelineConfig pipeCfg;
        pipeCfg.duplicatePolicy = DuplicatePolicy::Skip;
        ImportPipeline pipeline(registry, cache, prober, thumb, wave, pipeCfg);

        const QString copyPath = m_tempDir.filePath(QStringLiteral("managed_copy.mp4"));
        QVERIFY(QFile::copy(m_mp4Path, copyPath));

        ImportRequest req;
        req.pathUtf8 = toStdUtf8(copyPath);
        QVERIFY(pipeline.enqueueImport(req).ok());
        pipeline.waitForIdle();
        QCOMPARE(registry.count(), size_t{1});

        auto rec = registry.listAll().front();
        QCOMPARE(rec.availability, MediaAvailability::Online);
        QVERIFY(rec.metadata.has_value());
        QCOMPARE(rec.posterThumbnail.state, DerivedArtifactState::Ready);
        QCOMPARE(rec.waveform.state, DerivedArtifactState::Ready);
        QCOMPARE(rec.fullSha256.state, DerivedArtifactState::Ready);

        // Duplicate import with DuplicatePolicy::Skip keeps registry count at 1.
        QVERIFY(pipeline.enqueueImport(req).ok());
        pipeline.waitForIdle();
        QCOMPARE(registry.count(), size_t{1});

        // Modified source file is flagged ModifiedOnDisk without mutating AssetId.
        const auto originalId = rec.id;
        {
            QFile f(copyPath);
            QVERIFY(f.open(QIODevice::Append));
            f.write("extra-modified-bytes");
        }
        const auto modCheck = RelinkService::checkAssetAvailability(rec);
        QCOMPARE(modCheck.availability, MediaAvailability::ModifiedOnDisk);
        QCOMPARE(modCheck.assetId, originalId);

        // Missing source file is flagged Offline.
        QVERIFY(QFile::remove(copyPath));
        const auto missCheck = RelinkService::checkAssetAvailability(rec);
        QCOMPARE(missCheck.availability, MediaAvailability::Offline);
    }

    void repeatedOpenDecodeCleanupStress() {
        FFmpegProber prober;
        FFmpegThumbnailer thumb;
        const QString badPath = m_tempDir.filePath(QStringLiteral("fake.mp4"));
        CancelToken cancel;

        for (int i = 0; i < 50; ++i) {
            const auto okProbe = prober.probe(toStdUtf8(m_mp4Path), cancel);
            QVERIFY(okProbe.ok());

            const auto badProbe = prober.probe(toStdUtf8(badPath), cancel);
            QVERIFY(!badProbe.ok());

            std::stop_source src;
            src.request_stop();
            CancelToken cancelled{src.get_token(), {}};
            const auto cancelProbe = prober.probe(toStdUtf8(m_mp4Path), cancelled);
            QVERIFY(!cancelProbe.ok());
            QCOMPARE(cancelProbe.error->code, ErrorCode::Cancelled);

            if ((i % 10) == 0) {
                const auto okThumb = thumb.generate(toStdUtf8(m_mp4Path), std::nullopt, 64, cancel);
                QVERIFY(okThumb.ok());
            }
        }
    }

private:
    QString m_ffmpegBin;
    QTemporaryDir m_tempDir;
    QString m_mp4Path;
    QString m_mp4NtscPath;
    QString m_movPath;
    QString m_mkvPath;
    QString m_wavPath;
    QString m_mp3Path;
    QString m_videoOnlyPath;
    QString m_vfrPath;
    QString m_sarBasePath;
    QString m_rotSarPath;
    QString m_longWavPath;
};

QTEST_MAIN(TestMediaFfmpeg)
#include "test_media_ffmpeg.moc"
