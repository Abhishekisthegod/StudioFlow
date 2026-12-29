#include "media/ffmpeg/FFmpegProber.h"

#include "media/ffmpeg/FFmpegCommon.h"
#include "media/ffmpeg/FFmpegRaii.h"

extern "C" {
#include <libavcodec/codec_id.h>
#include <libavcodec/defs.h>
#include <libavutil/channel_layout.h>
#include <libavutil/dict.h>
#include <libavutil/mathematics.h>
#include <libavutil/pixdesc.h>
#include <libavutil/samplefmt.h>
}

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace studioflow::media::ffmpeg {

namespace {

constexpr int64_t kInitialProbeSizeBytes = 10LL * 1024LL * 1024LL;
constexpr int64_t kInitialAnalyzeDurationUs = 5LL * AV_TIME_BASE;
constexpr int64_t kRetryProbeSizeBytes = 50LL * 1024LL * 1024LL;
constexpr int64_t kRetryAnalyzeDurationUs = 15LL * AV_TIME_BASE;
constexpr size_t kMaxVfrSamplePackets = 120;

std::string safeCStr(const char *s) {
    return (s != nullptr) ? std::string(s) : std::string{};
}

std::string getDictValue(const AVDictionary *dict, const char *key) {
    if (dict == nullptr || key == nullptr) {
        return {};
    }
    const AVDictionaryEntry *entry = av_dict_get(dict, key, nullptr, 0);
    return (entry != nullptr && entry->value != nullptr) ? std::string(entry->value) : std::string{};
}

bool needsExtendedRetry(const AVFormatContext *ctx) noexcept {
    if (ctx == nullptr || ctx->iformat == nullptr || ctx->iformat->name == nullptr) {
        return false;
    }
    const std::string fmtName(ctx->iformat->name);
    const bool isBroadcastContainer =
        fmtName.find("mxf") != std::string::npos || fmtName.find("mpegts") != std::string::npos;
    if (!isBroadcastContainer) {
        return false;
    }
    for (unsigned int i = 0; i < ctx->nb_streams; ++i) {
        const AVStream *s = ctx->streams[i];
        if (s == nullptr || s->codecpar == nullptr) {
            continue;
        }
        if (s->codecpar->codec_type == AVMEDIA_TYPE_VIDEO &&
            (s->codecpar->width <= 0 || s->codecpar->height <= 0 || s->codecpar->format < 0)) {
            return true;
        }
    }
    return ctx->duration == AV_NOPTS_VALUE || ctx->duration <= 0;
}

bool isStillImageContainer(ContainerKind kind) noexcept {
    return kind == ContainerKind::Png || kind == ContainerKind::Jpeg ||
           kind == ContainerKind::Tiff || kind == ContainerKind::Webp;
}

bool hasRateMismatch(const RationalRate &avg, const RationalRate &real) noexcept {
    if (avg.num <= 0 || avg.den <= 0 || real.num <= 0 || real.den <= 0) {
        return false;
    }
    const double avgFps = static_cast<double>(avg.num) / static_cast<double>(avg.den);
    const double realFps = static_cast<double>(real.num) / static_cast<double>(real.den);
    if (realFps <= 0.0 || !std::isfinite(avgFps) || !std::isfinite(realFps)) {
        return false;
    }
    return std::abs((avgFps / realFps) - 1.0) > 0.02;
}

Result<bool> detectVfrBounded(
    AVFormatContext *ctx,
    int videoStreamIndex,
    const VideoStreamInfo &info,
    const CancelToken &cancel,
    InterruptState &interrupt
) {
    bool vfr = hasRateMismatch(info.avgFrameRate, info.realFrameRate);
    if (vfr) {
        return Result<bool>::success(true);
    }

    AVPacketPtr pkt(av_packet_alloc());
    if (!pkt) {
        return Result<bool>::failure(ErrorCode::IoError, "Failed to allocate AVPacket for VFR scan.");
    }

    std::vector<int64_t> ptsValues;
    std::vector<int64_t> dtsValues;
    ptsValues.reserve(kMaxVfrSamplePackets);
    dtsValues.reserve(kMaxVfrSamplePackets);

    size_t packetsRead = 0;
    while (packetsRead < kMaxVfrSamplePackets) {
        if (cancel.isCancelled()) {
            const bool timedOut = cancel.isTimedOut();
            interrupt.timedOut = timedOut;
            interrupt.cancelled = !timedOut;
            return Result<bool>::failure(
                timedOut ? ErrorCode::ProbeFailed : ErrorCode::Cancelled,
                timedOut ? "Timed out during frame-rate analysis." : "Cancelled during frame-rate analysis."
            );
        }

        const int readErr = av_read_frame(ctx, pkt.get());
        if (readErr < 0) {
            if (readErr == AVERROR_EOF) {
                break;
            }
            if (interrupt.timedOut || interrupt.cancelled || readErr == AVERROR_EXIT) {
                return Result<bool>::failure(
                    classifyAvError(readErr, interrupt),
                    "Frame-rate analysis interrupted: " + avErrorString(readErr)
                );
            }
            break;
        }

        if (pkt->stream_index == videoStreamIndex) {
            if (pkt->pts != AV_NOPTS_VALUE) {
                ptsValues.push_back(pkt->pts);
            }
            if (pkt->dts != AV_NOPTS_VALUE) {
                dtsValues.push_back(pkt->dts);
            }
            ++packetsRead;
        }
        av_packet_unref(pkt.get());
    }

    std::vector<int64_t> &timestamps = (ptsValues.size() >= 5) ? ptsValues : dtsValues;
    if (timestamps.size() < 5) {
        return Result<bool>::success(false);
    }

    std::sort(timestamps.begin(), timestamps.end());
    std::vector<int64_t> deltas;
    deltas.reserve(timestamps.size() - 1);
    for (size_t i = 1; i < timestamps.size(); ++i) {
        const int64_t diff = timestamps[i] - timestamps[i - 1];
        if (diff > 0) {
            deltas.push_back(diff);
        }
    }
    if (deltas.size() < 4) {
        return Result<bool>::success(false);
    }

    std::vector<int64_t> sortedDeltas = deltas;
    std::sort(sortedDeltas.begin(), sortedDeltas.end());
    const int64_t median = sortedDeltas[sortedDeltas.size() / 2];
    if (median <= 0) {
        return Result<bool>::success(false);
    }

    size_t deviatingCount = 0;
    for (int64_t delta : deltas) {
        const double relativeError =
            std::abs(static_cast<double>(delta - median)) / static_cast<double>(median);
        if (relativeError > 0.05) {
            ++deviatingCount;
        }
    }

    return Result<bool>::success((deviatingCount * 100U) > (deltas.size() * 2U));
}

}  // namespace

Result<MediaMetadata> FFmpegProber::probe(
    const std::string &utf8Path,
    const CancelToken &cancel
) {
    InterruptState interrupt{};
    interrupt.cancel = &cancel;

    auto openResult = openInputContext(utf8Path, interrupt, kInitialProbeSizeBytes, kInitialAnalyzeDurationUs);
    if (!openResult.ok()) {
        return Result<MediaMetadata>::failure(openResult.error->code, openResult.error->message);
    }

    AVFormatContextPtr ctx = std::move(*openResult.value);
    if (needsExtendedRetry(ctx.get()) && !cancel.isCancelled()) {
        auto retryResult = openInputContext(utf8Path, interrupt, kRetryProbeSizeBytes, kRetryAnalyzeDurationUs);
        if (retryResult.ok()) {
            ctx = std::move(*retryResult.value);
        } else if (retryResult.error->code == ErrorCode::Cancelled || interrupt.timedOut) {
            return Result<MediaMetadata>::failure(retryResult.error->code, retryResult.error->message);
        }
    }

    MediaMetadata meta;
    meta.containerName = (ctx->iformat != nullptr) ? safeCStr(ctx->iformat->name) : std::string{};
    meta.container = mapContainerKind(ctx->iformat != nullptr ? ctx->iformat->name : nullptr, utf8Path);
    meta.bitrateBps = (ctx->bit_rate > 0) ? ctx->bit_rate : 0;
    meta.startTimecode = getDictValue(ctx->metadata, "timecode");

    if (ctx->duration != AV_NOPTS_VALUE && ctx->duration > 0) {
        meta.duration = RationalTime{ctx->duration, AV_TIME_BASE};
    }

    int64_t maxStreamDurationUs = 0;
    int primaryVideoIndex = -1;

    for (unsigned int i = 0; i < ctx->nb_streams; ++i) {
        const AVStream *s = ctx->streams[i];
        if (s == nullptr || s->codecpar == nullptr) {
            continue;
        }
        const AVCodecParameters *par = s->codecpar;

        if (meta.startTimecode.empty()) {
            meta.startTimecode = getDictValue(s->metadata, "timecode");
        }

        if (s->duration != AV_NOPTS_VALUE && s->duration > 0 &&
            s->time_base.num > 0 && s->time_base.den > 0) {
            const int64_t streamUs = av_rescale_q(s->duration, s->time_base, AVRational{1, AV_TIME_BASE});
            if (streamUs > maxStreamDurationUs) {
                maxStreamDurationUs = streamUs;
            }
        }

        if (par->codec_type == AVMEDIA_TYPE_VIDEO) {
            // Do not treat embedded album art / cover pictures as video streams.
            if ((s->disposition & AV_DISPOSITION_ATTACHED_PIC) != 0) {
                continue;
            }

            VideoStreamInfo v;
            v.streamIndex = static_cast<int>(i);
            v.codec = safeCStr(avcodec_get_name(par->codec_id));
            if (par->profile != AV_PROFILE_UNKNOWN) {
                v.profile = safeCStr(avcodec_profile_name(par->codec_id, par->profile));
            }
            if (par->format >= 0) {
                v.pixelFormat = safeCStr(av_get_pix_fmt_name(static_cast<AVPixelFormat>(par->format)));
            }
            v.width = par->width;
            v.height = par->height;

            const RationalRate parSar = toRationalRate(par->sample_aspect_ratio);
            const RationalRate stmSar = toRationalRate(s->sample_aspect_ratio);
            if (parSar.num > 0) {
                v.sar = parSar;
            } else if (stmSar.num > 0) {
                v.sar = stmSar;
            } else {
                v.sar = RationalRate{1, 1};
            }

            v.rotationDeg = extractDisplayRotation(par);
            v.avgFrameRate = toRationalRate(s->avg_frame_rate);
            v.realFrameRate = toRationalRate(s->r_frame_rate);
            if (s->time_base.num > 0 && s->time_base.den > 0) {
                v.timeBase = RationalTime{s->time_base.num, s->time_base.den};
            }

            if (par->color_primaries != AVCOL_PRI_UNSPECIFIED) {
                v.colorPrimaries = safeCStr(av_color_primaries_name(par->color_primaries));
            }
            if (par->color_trc != AVCOL_TRC_UNSPECIFIED) {
                v.colorTransfer = safeCStr(av_color_transfer_name(par->color_trc));
            }
            if (par->color_space != AVCOL_SPC_UNSPECIFIED) {
                v.colorMatrix = safeCStr(av_color_space_name(par->color_space));
            }
            if (par->color_range != AVCOL_RANGE_UNSPECIFIED) {
                v.colorRange = safeCStr(av_color_range_name(par->color_range));
            }
            v.isHdr = isHdrTransfer(par->color_trc);
            v.bitrateBps = (par->bit_rate > 0) ? par->bit_rate : 0;

            if (primaryVideoIndex < 0) {
                primaryVideoIndex = static_cast<int>(i);
            }
            meta.videoStreams.push_back(std::move(v));
        } else if (par->codec_type == AVMEDIA_TYPE_AUDIO) {
            AudioStreamInfo a;
            a.streamIndex = static_cast<int>(i);
            a.codec = safeCStr(avcodec_get_name(par->codec_id));
            if (par->format >= 0) {
                a.sampleFormat = safeCStr(av_get_sample_fmt_name(static_cast<AVSampleFormat>(par->format)));
            }
            a.sampleRate = par->sample_rate;
            a.channels = par->ch_layout.nb_channels;
            char layoutBuf[128]{};
            if (av_channel_layout_describe(&par->ch_layout, layoutBuf, sizeof(layoutBuf)) >= 0) {
                a.channelLayout = std::string(layoutBuf);
            }
            a.bitrateBps = (par->bit_rate > 0) ? par->bit_rate : 0;
            a.language = getDictValue(s->metadata, "language");
            meta.audioStreams.push_back(std::move(a));
        } else if (par->codec_type == AVMEDIA_TYPE_SUBTITLE) {
            SubtitleStreamInfo sub;
            sub.streamIndex = static_cast<int>(i);
            sub.codec = safeCStr(avcodec_get_name(par->codec_id));
            sub.language = getDictValue(s->metadata, "language");
            sub.isDefault = (s->disposition & AV_DISPOSITION_DEFAULT) != 0;
            sub.isForced = (s->disposition & AV_DISPOSITION_FORCED) != 0;
            meta.subtitleStreams.push_back(std::move(sub));
        }
    }

    if (!meta.duration.has_value() && maxStreamDurationUs > 0) {
        meta.duration = RationalTime{maxStreamDurationUs, AV_TIME_BASE};
    }

    if (!meta.hasVideo() && !meta.hasAudio()) {
        return Result<MediaMetadata>::failure(
            ErrorCode::UnsupportedFormat,
            "Media file contains no supported video or audio streams."
        );
    }

    if (primaryVideoIndex >= 0 && !meta.videoStreams.empty() && !isStillImageContainer(meta.container)) {
        auto vfrResult = detectVfrBounded(ctx.get(), primaryVideoIndex, meta.videoStreams.front(), cancel, interrupt);
        if (!vfrResult.ok()) {
            return Result<MediaMetadata>::failure(vfrResult.error->code, vfrResult.error->message);
        }
        meta.videoStreams.front().isVfr = *vfrResult.value;
    }

    return Result<MediaMetadata>::success(std::move(meta));
}

}  // namespace studioflow::media::ffmpeg
