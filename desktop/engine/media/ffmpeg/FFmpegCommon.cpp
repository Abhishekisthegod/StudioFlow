#include "media/ffmpeg/FFmpegCommon.h"

#include "media/MediaValidator.h"
#include "media/PathUtils.h"

extern "C" {
#include <libavutil/display.h>
#include <libavutil/error.h>
}

#include <QByteArray>
#include <QFile>
#include <QString>
#include <array>
#include <cmath>
#include <cstring>
#include <span>

namespace studioflow::media::ffmpeg {

int interruptCallback(void *opaque) noexcept {
    auto *state = static_cast<InterruptState *>(opaque);
    if (state == nullptr || state->cancel == nullptr) {
        return 0;
    }
    if (state->cancel->isTimedOut()) {
        state->timedOut = true;
        return 1;
    }
    if (state->cancel->stopToken.stop_requested()) {
        state->cancelled = true;
        return 1;
    }
    return 0;
}

std::string avErrorString(int errnum) {
    char buf[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(errnum, buf, sizeof(buf));
    return std::string(buf);
}

ErrorCode classifyAvError(int errnum, const InterruptState &interrupt) noexcept {
    if (interrupt.timedOut) {
        return ErrorCode::ProbeFailed;
    }
    if (interrupt.cancelled || errnum == AVERROR_EXIT) {
        return ErrorCode::Cancelled;
    }
    if (errnum == AVERROR(ENOENT)) {
        return ErrorCode::MediaOffline;
    }
    if (errnum == AVERROR(EACCES) || errnum == AVERROR(EPERM)) {
        return ErrorCode::IoError;
    }
    if (errnum == AVERROR_DECODER_NOT_FOUND || errnum == AVERROR_DEMUXER_NOT_FOUND ||
        errnum == AVERROR_PROTOCOL_NOT_FOUND || errnum == AVERROR_PATCHWELCOME) {
        return ErrorCode::UnsupportedFormat;
    }
    if (errnum == AVERROR_INVALIDDATA || errnum == AVERROR_EOF) {
        return ErrorCode::CorruptMedia;
    }
    return ErrorCode::ProbeFailed;
}

std::string toFfmpegPathUtf8(const std::string &utf8Path) {
    const std::string norm = normalizePathUtf8(utf8Path);
    if (norm.empty()) {
        return {};
    }
#ifdef Q_OS_WIN
    const QString winPath = toWinLongPath(norm);
    const QByteArray bytes = winPath.toUtf8();
    return std::string(bytes.constData(), static_cast<size_t>(bytes.size()));
#else
    return norm;
#endif
}

Result<AVFormatContextPtr> openInputContext(
    const std::string &utf8Path,
    InterruptState &interrupt,
    int64_t probeSizeBytes,
    int64_t analyzeDurationUs
) {
    if (interrupt.cancel != nullptr && interrupt.cancel->isCancelled()) {
        const bool timedOut = interrupt.cancel->isTimedOut();
        interrupt.timedOut = timedOut;
        interrupt.cancelled = !timedOut;
        return Result<AVFormatContextPtr>::failure(
            timedOut ? ErrorCode::ProbeFailed : ErrorCode::Cancelled,
            timedOut ? "Operation timed out before opening media." : "Operation cancelled before opening media."
        );
    }

    const std::string openPath = toFfmpegPathUtf8(utf8Path);
    if (openPath.empty()) {
        return Result<AVFormatContextPtr>::failure(ErrorCode::InvalidArgument, "Media path must not be empty.");
    }

    AVFormatContext *raw = avformat_alloc_context();
    if (raw == nullptr) {
        return Result<AVFormatContextPtr>::failure(ErrorCode::IoError, "Failed to allocate AVFormatContext.");
    }

    raw->interrupt_callback.callback = &interruptCallback;
    raw->interrupt_callback.opaque = &interrupt;
    raw->probesize = probeSizeBytes;
    raw->max_analyze_duration = analyzeDurationUs;

    const int openErr = avformat_open_input(&raw, openPath.c_str(), nullptr, nullptr);
    if (openErr < 0) {
        // avformat_open_input frees raw and sets it to nullptr on failure.
        return Result<AVFormatContextPtr>::failure(
            classifyAvError(openErr, interrupt),
            "Failed to open media: " + avErrorString(openErr)
        );
    }

    AVFormatContextPtr ctx(raw);
    const int infoErr = avformat_find_stream_info(ctx.get(), nullptr);
    if (infoErr < 0) {
        return Result<AVFormatContextPtr>::failure(
            classifyAvError(infoErr, interrupt),
            "Failed to read stream info: " + avErrorString(infoErr)
        );
    }

    return Result<AVFormatContextPtr>::success(std::move(ctx));
}

int normalizeRotationDeg(double rawDegrees) noexcept {
    if (!std::isfinite(rawDegrees)) {
        return 0;
    }
    // FFmpeg display rotation is counter-clockwise in [-180, 180]; normalize to clockwise {0,90,180,270}.
    double cw = std::fmod(-rawDegrees, 360.0);
    if (cw < 0.0) {
        cw += 360.0;
    }
    const int rounded = static_cast<int>(std::llround(cw / 90.0)) * 90;
    return rounded % 360;
}

int extractDisplayRotation(const AVCodecParameters *codecpar) noexcept {
    if (codecpar == nullptr || codecpar->coded_side_data == nullptr || codecpar->nb_coded_side_data <= 0) {
        return 0;
    }
    const AVPacketSideData *sd = av_packet_side_data_get(
        codecpar->coded_side_data,
        codecpar->nb_coded_side_data,
        AV_PKT_DATA_DISPLAYMATRIX
    );
    if (sd == nullptr || sd->data == nullptr || sd->size < static_cast<size_t>(9 * sizeof(int32_t))) {
        return 0;
    }
    const auto *matrix = reinterpret_cast<const int32_t *>(sd->data);
    return normalizeRotationDeg(av_display_rotation_get(matrix));
}

ContainerKind mapContainerKind(const char *iformatName, const std::string &utf8Path) {
    if (iformatName != nullptr) {
        const std::string name(iformatName);
        if (name.find("matroska") != std::string::npos) {
            return (extractLowerExtension(utf8Path) == ".webm") ? ContainerKind::Webm : ContainerKind::Mkv;
        }
        if (name.find("webm") != std::string::npos) {
            return ContainerKind::Webm;
        }
        if (name.find("mov") != std::string::npos || name.find("mp4") != std::string::npos) {
            return (extractLowerExtension(utf8Path) == ".mov") ? ContainerKind::Mov : ContainerKind::Mp4;
        }
        if (name == "wav") return ContainerKind::Wav;
        if (name == "flac") return ContainerKind::Flac;
        if (name == "mp3") return ContainerKind::Mp3;
        if (name == "mxf") return ContainerKind::Mxf;
        if (name.find("png") != std::string::npos) return ContainerKind::Png;
        if (name.find("jpeg") != std::string::npos || name.find("mjpeg") != std::string::npos) return ContainerKind::Jpeg;
        if (name.find("tiff") != std::string::npos) return ContainerKind::Tiff;
        if (name.find("webp") != std::string::npos) return ContainerKind::Webp;
    }

    // Fallback to M2a header sniffing when FFmpeg reports a generic image2/pipe demuxer.
    QFile file(toWinLongPath(normalizePathUtf8(utf8Path)));
    if (file.open(QIODevice::ReadOnly)) {
        std::array<uint8_t, 64> header{};
        const qint64 n = file.read(reinterpret_cast<char *>(header.data()), static_cast<qint64>(header.size()));
        if (n > 0) {
            return sniffContainerMagic(std::span<const uint8_t>(header.data(), static_cast<size_t>(n)));
        }
    }
    return ContainerKind::Unknown;
}

bool isHdrTransfer(AVColorTransferCharacteristic trc) noexcept {
    return trc == AVCOL_TRC_SMPTE2084 || trc == AVCOL_TRC_ARIB_STD_B67;
}

RationalRate toRationalRate(AVRational r) noexcept {
    if (r.num <= 0 || r.den <= 0) {
        return RationalRate{0, 1};
    }
    return RationalRate{static_cast<int64_t>(r.num), static_cast<int64_t>(r.den)};
}

}  // namespace studioflow::media::ffmpeg
