#include "media/ffmpeg/FFmpegThumbnailer.h"

#include "media/ffmpeg/FFmpegCommon.h"
#include "media/ffmpeg/FFmpegRaii.h"

extern "C" {
#include <libavutil/imgutils.h>
#include <libavutil/mathematics.h>
}

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace studioflow::media::ffmpeg {

namespace {

constexpr int kMinTargetMaxHeight = 16;
constexpr int kMaxTargetMaxHeight = 2160;
constexpr int kMaxDecodedDimension = 16384;

bool isStillContainer(ContainerKind kind) noexcept {
    return kind == ContainerKind::Png || kind == ContainerKind::Jpeg ||
           kind == ContainerKind::Tiff || kind == ContainerKind::Webp;
}

ImageBuffer rotateRgba8(const std::vector<uint8_t> &src, int srcW, int srcH, int rotationDeg) {
    const int srcStride = srcW * 4;
    if (rotationDeg == 0) {
        ImageBuffer out;
        out.width = srcW;
        out.height = srcH;
        out.strideBytes = srcStride;
        out.format = PixelFormat::Rgba8;
        out.pixels = src;
        return out;
    }

    const bool swapDims = (rotationDeg == 90 || rotationDeg == 270);
    const int dstW = swapDims ? srcH : srcW;
    const int dstH = swapDims ? srcW : srcH;
    const int dstStride = dstW * 4;

    ImageBuffer out;
    out.width = dstW;
    out.height = dstH;
    out.strideBytes = dstStride;
    out.format = PixelFormat::Rgba8;
    out.pixels.resize(static_cast<size_t>(dstStride) * static_cast<size_t>(dstH));

    for (int y = 0; y < srcH; ++y) {
        for (int x = 0; x < srcW; ++x) {
            int dx = x;
            int dy = y;
            if (rotationDeg == 90) {
                dx = srcH - 1 - y;
                dy = x;
            } else if (rotationDeg == 180) {
                dx = srcW - 1 - x;
                dy = srcH - 1 - y;
            } else if (rotationDeg == 270) {
                dx = y;
                dy = srcW - 1 - x;
            }
            const size_t srcOff = static_cast<size_t>(y) * static_cast<size_t>(srcStride) +
                                  static_cast<size_t>(x) * 4U;
            const size_t dstOff = static_cast<size_t>(dy) * static_cast<size_t>(dstStride) +
                                  static_cast<size_t>(dx) * 4U;
            std::memcpy(out.pixels.data() + dstOff, src.data() + srcOff, 4U);
        }
    }
    return out;
}

Result<AVFramePtr> cloneFrame(const AVFrame *src) {
    AVFrame *cloned = av_frame_clone(src);
    if (cloned == nullptr) {
        return Result<AVFramePtr>::failure(ErrorCode::IoError, "Failed to clone decoded video frame.");
    }
    return Result<AVFramePtr>::success(AVFramePtr(cloned));
}

}  // namespace

Result<ImageBuffer> FFmpegThumbnailer::generate(
    const std::string &utf8Path,
    std::optional<RationalTime> sourceTime,
    int targetMaxHeight,
    const CancelToken &cancel
) {
    if (targetMaxHeight < kMinTargetMaxHeight || targetMaxHeight > kMaxTargetMaxHeight) {
        return Result<ImageBuffer>::failure(
            ErrorCode::InvalidArgument,
            "targetMaxHeight must be in [16, 2160]."
        );
    }

    InterruptState interrupt{};
    interrupt.cancel = &cancel;

    auto openResult = openInputContext(utf8Path, interrupt);
    if (!openResult.ok()) {
        return Result<ImageBuffer>::failure(openResult.error->code, openResult.error->message);
    }
    AVFormatContextPtr ctx = std::move(*openResult.value);

    const ContainerKind container =
        mapContainerKind(ctx->iformat != nullptr ? ctx->iformat->name : nullptr, utf8Path);

    int videoIdx = -1;
    for (unsigned int i = 0; i < ctx->nb_streams; ++i) {
        const AVStream *s = ctx->streams[i];
        if (s == nullptr || s->codecpar == nullptr) {
            continue;
        }
        if (s->codecpar->codec_type == AVMEDIA_TYPE_VIDEO &&
            (s->disposition & AV_DISPOSITION_ATTACHED_PIC) == 0) {
            videoIdx = static_cast<int>(i);
            break;
        }
    }
    if (videoIdx < 0) {
        return Result<ImageBuffer>::failure(
            ErrorCode::InvalidArgument,
            "Media file contains no video stream for thumbnail generation."
        );
    }

    const AVStream *stream = ctx->streams[videoIdx];
    const AVCodecParameters *par = stream->codecpar;
    if (par->width > kMaxDecodedDimension || par->height > kMaxDecodedDimension) {
        return Result<ImageBuffer>::failure(
            ErrorCode::CorruptMedia,
            "Video dimensions exceed maximum supported thumbnail decode limit."
        );
    }

    const AVCodec *decoder = avcodec_find_decoder(par->codec_id);
    if (decoder == nullptr) {
        return Result<ImageBuffer>::failure(
            ErrorCode::UnsupportedFormat,
            std::string("No decoder available for video codec: ") + avcodec_get_name(par->codec_id)
        );
    }

    AVCodecContextPtr dec(avcodec_alloc_context3(decoder));
    if (!dec) {
        return Result<ImageBuffer>::failure(ErrorCode::IoError, "Failed to allocate video decoder context.");
    }
    if (avcodec_parameters_to_context(dec.get(), par) < 0) {
        return Result<ImageBuffer>::failure(ErrorCode::ProbeFailed, "Failed to copy video codec parameters.");
    }
    dec->thread_count = 1;

    const int openDecErr = avcodec_open2(dec.get(), decoder, nullptr);
    if (openDecErr < 0) {
        return Result<ImageBuffer>::failure(
            ErrorCode::UnsupportedFormat,
            "Failed to open video decoder: " + avErrorString(openDecErr)
        );
    }

    int64_t targetTs = 0;
    const bool still = isStillContainer(container);
    if (!still && stream->time_base.num > 0 && stream->time_base.den > 0) {
        if (sourceTime.has_value() && sourceTime->timescale > 0 && sourceTime->value > 0) {
            if (sourceTime->timescale <= 1'000'000'000) {
                targetTs = av_rescale_q(
                    sourceTime->value,
                    AVRational{1, static_cast<int>(sourceTime->timescale)},
                    stream->time_base
                );
            } else {
                const double sec = static_cast<double>(sourceTime->value) / static_cast<double>(sourceTime->timescale);
                targetTs = static_cast<int64_t>(
                    std::llround(sec * static_cast<double>(stream->time_base.den) / static_cast<double>(stream->time_base.num))
                );
            }
        } else if (ctx->duration != AV_NOPTS_VALUE && ctx->duration > AV_TIME_BASE) {
            const int64_t targetUs = std::min<int64_t>(ctx->duration / 10, 2LL * AV_TIME_BASE);
            targetTs = av_rescale_q(targetUs, AVRational{1, AV_TIME_BASE}, stream->time_base);
        }
    }

    if (targetTs > 0) {
        const int seekErr = av_seek_frame(ctx.get(), videoIdx, targetTs, AVSEEK_FLAG_BACKWARD);
        if (interrupt.timedOut || interrupt.cancelled) {
            return Result<ImageBuffer>::failure(
                classifyAvError(seekErr, interrupt),
                "Thumbnail seek interrupted."
            );
        }
        avcodec_flush_buffers(dec.get());
    }

    AVPacketPtr pkt(av_packet_alloc());
    AVFramePtr frame(av_frame_alloc());
    if (!pkt || !frame) {
        return Result<ImageBuffer>::failure(ErrorCode::IoError, "Failed to allocate AVPacket/AVFrame.");
    }

    AVFramePtr chosen;
    AVFramePtr lastDecoded;
    bool eofReached = false;
    bool flushing = false;
    bool hasPendingPacket = false;

    while (!chosen) {
        if (cancel.isCancelled()) {
            const bool timedOut = cancel.isTimedOut();
            interrupt.timedOut = timedOut;
            interrupt.cancelled = !timedOut;
            return Result<ImageBuffer>::failure(
                timedOut ? ErrorCode::ProbeFailed : ErrorCode::Cancelled,
                timedOut ? "Timed out generating thumbnail." : "Thumbnail generation cancelled."
            );
        }

        if (!eofReached && !hasPendingPacket) {
            const int readErr = av_read_frame(ctx.get(), pkt.get());
            if (readErr < 0) {
                if (readErr == AVERROR_EOF) {
                    eofReached = true;
                } else {
                    return Result<ImageBuffer>::failure(
                        classifyAvError(readErr, interrupt),
                        "Failed reading video packet: " + avErrorString(readErr)
                    );
                }
            } else if (pkt->stream_index != videoIdx) {
                av_packet_unref(pkt.get());
                continue;
            } else {
                hasPendingPacket = true;
            }
        }

        int sendErr = 0;
        if (eofReached && !hasPendingPacket) {
            if (!flushing) {
                sendErr = avcodec_send_packet(dec.get(), nullptr);
                flushing = true;
            }
        } else {
            sendErr = avcodec_send_packet(dec.get(), pkt.get());
            if (sendErr != AVERROR(EAGAIN)) {
                av_packet_unref(pkt.get());
                hasPendingPacket = false;
            }
        }

        if (sendErr < 0 && sendErr != AVERROR(EAGAIN) && sendErr != AVERROR_EOF) {
            return Result<ImageBuffer>::failure(
                ErrorCode::CorruptMedia,
                "Failed sending video packet to decoder: " + avErrorString(sendErr)
            );
        }

        while (true) {
            const int recvErr = avcodec_receive_frame(dec.get(), frame.get());
            if (recvErr == AVERROR(EAGAIN)) {
                break;
            }
            if (recvErr == AVERROR_EOF) {
                break;
            }
            if (recvErr < 0) {
                return Result<ImageBuffer>::failure(
                    ErrorCode::CorruptMedia,
                    "Failed decoding video frame: " + avErrorString(recvErr)
                );
            }

            const int64_t ts = frame->best_effort_timestamp;
            auto cloned = cloneFrame(frame.get());
            av_frame_unref(frame.get());
            if (!cloned.ok()) {
                return Result<ImageBuffer>::failure(cloned.error->code, cloned.error->message);
            }

            if (targetTs <= 0 || ts == AV_NOPTS_VALUE || ts >= targetTs) {
                chosen = std::move(*cloned.value);
                break;
            }
            lastDecoded = std::move(*cloned.value);
        }

        if (eofReached && flushing && !chosen) {
            break;
        }
    }

    if (!chosen) {
        chosen = std::move(lastDecoded);
    }
    if (!chosen) {
        return Result<ImageBuffer>::failure(
            ErrorCode::CorruptMedia,
            "Failed to decode any usable video frame for thumbnail."
        );
    }

    const int srcW = chosen->width;
    const int srcH = chosen->height;
    if (srcW <= 0 || srcH <= 0 || srcW > kMaxDecodedDimension || srcH > kMaxDecodedDimension) {
        return Result<ImageBuffer>::failure(
            ErrorCode::CorruptMedia,
            "Decoded video frame dimensions are invalid or exceed limits."
        );
    }

    RationalRate sar = toRationalRate(chosen->sample_aspect_ratio);
    if (sar.num <= 0) {
        sar = toRationalRate(par->sample_aspect_ratio);
    }
    if (sar.num <= 0) {
        sar = toRationalRate(stream->sample_aspect_ratio);
    }
    if (sar.num <= 0) {
        sar = RationalRate{1, 1};
    }

    const int rotationDeg = extractDisplayRotation(par);
    const bool swapDims = (rotationDeg == 90 || rotationDeg == 270);

    const double dispW = static_cast<double>(srcW) * (static_cast<double>(sar.num) / static_cast<double>(sar.den));
    const double dispH = static_cast<double>(srcH);
    const double maxDispDim = std::max(dispW, dispH);
    const double scale = static_cast<double>(targetMaxHeight) / std::max(1.0, maxDispDim);

    const int preRotW = std::max(1, static_cast<int>(std::llround(dispW * scale)));
    const int preRotH = std::max(1, static_cast<int>(std::llround(dispH * scale)));
    const bool isDownscale = (preRotW < srcW || preRotH < srcH);
    const int swsFlags = isDownscale ? SWS_AREA : SWS_BILINEAR;

    SwsContextPtr sws(sws_getContext(
        srcW,
        srcH,
        static_cast<AVPixelFormat>(chosen->format),
        preRotW,
        preRotH,
        AV_PIX_FMT_RGBA,
        swsFlags,
        nullptr,
        nullptr,
        nullptr
    ));
    if (!sws) {
        return Result<ImageBuffer>::failure(
            ErrorCode::UnsupportedFormat,
            "Failed to initialize libswscale context for thumbnail conversion."
        );
    }

    const int preRotStride = preRotW * 4;
    std::vector<uint8_t> preRotPixels(static_cast<size_t>(preRotStride) * static_cast<size_t>(preRotH));
    uint8_t *dstData[4] = {preRotPixels.data(), nullptr, nullptr, nullptr};
    int dstLinesize[4] = {preRotStride, 0, 0, 0};

    const int scaledRows = sws_scale(
        sws.get(),
        chosen->data,
        chosen->linesize,
        0,
        srcH,
        dstData,
        dstLinesize
    );
    if (scaledRows <= 0) {
        return Result<ImageBuffer>::failure(
            ErrorCode::CorruptMedia,
            "libswscale failed while converting thumbnail frame to RGBA."
        );
    }

    (void)swapDims;
    return Result<ImageBuffer>::success(rotateRgba8(preRotPixels, preRotW, preRotH, rotationDeg));
}

}  // namespace studioflow::media::ffmpeg
