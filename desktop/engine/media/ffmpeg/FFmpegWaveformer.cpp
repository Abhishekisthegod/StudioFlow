#include "media/ffmpeg/FFmpegWaveformer.h"

#include "media/WaveformFormat.h"
#include "media/ffmpeg/FFmpegCommon.h"
#include "media/ffmpeg/FFmpegRaii.h"

extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/mathematics.h>
#include <libavutil/samplefmt.h>
}

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace studioflow::media::ffmpeg {

namespace {

constexpr std::array<uint32_t, 4> kSamplesPerBucketLadder = {64U, 512U, 4096U, 32768U};

int16_t sanitizeAndQuantize(float sample) noexcept {
    if (!std::isfinite(sample)) {
        return 0;
    }
    const float clamped = std::clamp(sample, -1.0f, 1.0f);
    return static_cast<int16_t>(std::lrint(clamped * 32767.0f));
}

struct LevelAccumulator {
    uint32_t samplesPerBucket = 64;
    uint32_t countInBucket = 0;
    std::vector<float> minVals;
    std::vector<float> maxVals;
    WaveformLevel level;

    LevelAccumulator(uint32_t spb, uint32_t channels)
        : samplesPerBucket(spb),
          minVals(channels, std::numeric_limits<float>::infinity()),
          maxVals(channels, -std::numeric_limits<float>::infinity()) {
        level.samplesPerBucket = spb;
    }

    Result<void> flushBucket(uint32_t channels, uint64_t &runningBytes) {
        if (countInBucket == 0) {
            return Result<void>::success();
        }
        if (level.bucketCount >= SfpkLimits::kMaxBucketsPerLevel) {
            return Result<void>::failure(
                ErrorCode::CorruptMedia,
                "Waveform exceeds maximum allowed .sfpk bucket count."
            );
        }
        const uint64_t addedBytes = static_cast<uint64_t>(channels) * 4ULL;
        if (addedBytes > SfpkLimits::kMaxFileSizeBytes ||
            runningBytes > SfpkLimits::kMaxFileSizeBytes - addedBytes) {
            return Result<void>::failure(
                ErrorCode::CorruptMedia,
                "Waveform exceeds maximum allowed .sfpk file size."
            );
        }
        runningBytes += addedBytes;

        for (uint32_t ch = 0; ch < channels; ++ch) {
            PeakSample p;
            p.minVal = sanitizeAndQuantize(minVals[ch]);
            p.maxVal = sanitizeAndQuantize(maxVals[ch]);
            level.peaks.push_back(p);
            minVals[ch] = std::numeric_limits<float>::infinity();
            maxVals[ch] = -std::numeric_limits<float>::infinity();
        }
        ++level.bucketCount;
        countInBucket = 0;
        return Result<void>::success();
    }

    Result<void> pushInterleavedFrame(const float *frameSamples, uint32_t channels, uint64_t &runningBytes) {
        for (uint32_t ch = 0; ch < channels; ++ch) {
            const float v = std::isfinite(frameSamples[ch]) ? std::clamp(frameSamples[ch], -1.0f, 1.0f) : 0.0f;
            if (v < minVals[ch]) {
                minVals[ch] = v;
            }
            if (v > maxVals[ch]) {
                maxVals[ch] = v;
            }
        }
        ++countInBucket;
        if (countInBucket >= samplesPerBucket) {
            return flushBucket(channels, runningBytes);
        }
        return Result<void>::success();
    }
};

}  // namespace

Result<WaveformStats> FFmpegWaveformer::generateToFile(
    const std::string &utf8Path,
    int audioStreamIndex,
    const QString &outputSfpkPath,
    const CancelToken &cancel,
    std::function<void(float progress)> onProgress
) {
    if (outputSfpkPath.isEmpty()) {
        return Result<WaveformStats>::failure(ErrorCode::InvalidArgument, "Output .sfpk path must not be empty.");
    }
    if (audioStreamIndex < 0) {
        return Result<WaveformStats>::failure(ErrorCode::InvalidArgument, "Audio stream index must be non-negative.");
    }

    InterruptState interrupt{};
    interrupt.cancel = &cancel;

    auto openResult = openInputContext(utf8Path, interrupt);
    if (!openResult.ok()) {
        return Result<WaveformStats>::failure(openResult.error->code, openResult.error->message);
    }
    AVFormatContextPtr ctx = std::move(*openResult.value);

    if (static_cast<unsigned int>(audioStreamIndex) >= ctx->nb_streams) {
        return Result<WaveformStats>::failure(
            ErrorCode::InvalidArgument,
            "Requested audio stream index is out of range."
        );
    }

    const AVStream *stream = ctx->streams[audioStreamIndex];
    if (stream == nullptr || stream->codecpar == nullptr ||
        stream->codecpar->codec_type != AVMEDIA_TYPE_AUDIO) {
        return Result<WaveformStats>::failure(
            ErrorCode::InvalidArgument,
            "Requested stream is not an audio stream."
        );
    }

    const AVCodecParameters *par = stream->codecpar;
    const int sampleRate = par->sample_rate;
    const int channels = par->ch_layout.nb_channels;
    if (sampleRate < static_cast<int>(SfpkLimits::kMinSampleRate) ||
        sampleRate > static_cast<int>(SfpkLimits::kMaxSampleRate)) {
        return Result<WaveformStats>::failure(
            ErrorCode::UnsupportedFormat,
            "Audio sample rate is outside supported .sfpk limits."
        );
    }
    if (channels <= 0 || channels > static_cast<int>(SfpkLimits::kMaxChannels)) {
        return Result<WaveformStats>::failure(
            ErrorCode::UnsupportedFormat,
            "Audio channel count is outside supported .sfpk limits (1..32)."
        );
    }

    const AVCodec *decoder = avcodec_find_decoder(par->codec_id);
    if (decoder == nullptr) {
        return Result<WaveformStats>::failure(
            ErrorCode::UnsupportedFormat,
            std::string("No decoder available for audio codec: ") + avcodec_get_name(par->codec_id)
        );
    }

    AVCodecContextPtr dec(avcodec_alloc_context3(decoder));
    if (!dec) {
        return Result<WaveformStats>::failure(ErrorCode::IoError, "Failed to allocate audio decoder context.");
    }
    if (avcodec_parameters_to_context(dec.get(), par) < 0) {
        return Result<WaveformStats>::failure(ErrorCode::ProbeFailed, "Failed to copy audio codec parameters.");
    }
    dec->thread_count = 1;

    const int openDecErr = avcodec_open2(dec.get(), decoder, nullptr);
    if (openDecErr < 0) {
        return Result<WaveformStats>::failure(
            ErrorCode::UnsupportedFormat,
            "Failed to open audio decoder: " + avErrorString(openDecErr)
        );
    }

    ChannelLayoutGuard layoutGuard;
    if (dec->ch_layout.order != AV_CHANNEL_ORDER_UNSPEC) {
        if (av_channel_layout_copy(&layoutGuard.layout, &dec->ch_layout) < 0) {
            return Result<WaveformStats>::failure(ErrorCode::IoError, "Failed to copy audio channel layout.");
        }
    } else {
        av_channel_layout_default(&layoutGuard.layout, channels);
    }

    SwrContext *rawSwr = nullptr;
    const int swrOptErr = swr_alloc_set_opts2(
        &rawSwr,
        &layoutGuard.layout,
        AV_SAMPLE_FMT_FLT,
        sampleRate,
        &layoutGuard.layout,
        dec->sample_fmt,
        sampleRate,
        0,
        nullptr
    );
    SwrContextPtr swr(rawSwr);
    if (swrOptErr < 0 || !swr) {
        return Result<WaveformStats>::failure(
            ErrorCode::UnsupportedFormat,
            "Failed to configure libswresample context: " + avErrorString(swrOptErr)
        );
    }
    const int swrInitErr = swr_init(swr.get());
    if (swrInitErr < 0) {
        return Result<WaveformStats>::failure(
            ErrorCode::UnsupportedFormat,
            "Failed to initialize libswresample context: " + avErrorString(swrInitErr)
        );
    }

    const auto uChannels = static_cast<uint32_t>(channels);
    uint64_t runningBytes = static_cast<uint64_t>(SfpkLimits::kHeaderSize) +
                            static_cast<uint64_t>(kSamplesPerBucketLadder.size()) *
                                static_cast<uint64_t>(SfpkLimits::kLevelEntrySize) +
                            static_cast<uint64_t>(SfpkLimits::kTrailerSize);

    std::vector<LevelAccumulator> accumulators;
    accumulators.reserve(kSamplesPerBucketLadder.size());
    for (uint32_t spb : kSamplesPerBucketLadder) {
        accumulators.emplace_back(spb, uChannels);
    }

    int64_t expectedFrames = 0;
    if (stream->duration != AV_NOPTS_VALUE && stream->duration > 0 &&
        stream->time_base.num > 0 && stream->time_base.den > 0) {
        expectedFrames = av_rescale_q(stream->duration, stream->time_base, AVRational{1, sampleRate});
    } else if (ctx->duration != AV_NOPTS_VALUE && ctx->duration > 0) {
        expectedFrames = av_rescale_q(ctx->duration, AVRational{1, AV_TIME_BASE}, AVRational{1, sampleRate});
    }

    uint64_t totalFrames = 0;
    float lastReportedProgress = 0.0f;
    std::vector<float> resampledBuf;

    auto consumeResampled = [&](int outSamples) -> Result<void> {
        for (int sIdx = 0; sIdx < outSamples; ++sIdx) {
            const float *framePtr = resampledBuf.data() + static_cast<size_t>(sIdx) * static_cast<size_t>(uChannels);
            for (auto &acc : accumulators) {
                auto r = acc.pushInterleavedFrame(framePtr, uChannels, runningBytes);
                if (!r.ok()) {
                    return r;
                }
            }
        }
        totalFrames += static_cast<uint64_t>(outSamples);
        if (onProgress && expectedFrames > 0) {
            const float progress = std::clamp(
                static_cast<float>(static_cast<double>(totalFrames) / static_cast<double>(expectedFrames)),
                0.0f,
                0.99f
            );
            if (progress > lastReportedProgress + 0.01f) {
                lastReportedProgress = progress;
                onProgress(progress);
            }
        }
        return Result<void>::success();
    };

    auto convertFrame = [&](const AVFrame *f) -> Result<void> {
        if (f != nullptr) {
            if (f->sample_rate != sampleRate || f->ch_layout.nb_channels != channels ||
                f->format != dec->sample_fmt) {
                return Result<void>::failure(
                    ErrorCode::UnsupportedFormat,
                    "Mid-stream audio format change is not supported for waveform generation."
                );
            }
        }
        const int inSamples = (f != nullptr) ? f->nb_samples : 0;
        const int64_t delay = swr_get_delay(swr.get(), sampleRate);
        const int maxOutSamples = static_cast<int>(std::max<int64_t>(
            1,
            delay + inSamples + 32
        ));
        resampledBuf.resize(static_cast<size_t>(maxOutSamples) * static_cast<size_t>(uChannels));

        uint8_t *outPlanes[1] = {reinterpret_cast<uint8_t *>(resampledBuf.data())};
        const uint8_t *const *inPlanes = (f != nullptr)
            ? const_cast<const uint8_t *const *>(f->extended_data)
            : nullptr;

        const int converted = swr_convert(swr.get(), outPlanes, maxOutSamples, inPlanes, inSamples);
        if (converted < 0) {
            return Result<void>::failure(
                ErrorCode::CorruptMedia,
                "Failed resampling audio samples: " + avErrorString(converted)
            );
        }
        if (converted > 0) {
            return consumeResampled(converted);
        }
        return Result<void>::success();
    };

    AVPacketPtr pkt(av_packet_alloc());
    AVFramePtr frame(av_frame_alloc());
    if (!pkt || !frame) {
        return Result<WaveformStats>::failure(ErrorCode::IoError, "Failed to allocate AVPacket/AVFrame.");
    }

    bool eofReached = false;
    bool flushing = false;
    bool hasPendingPacket = false;
    while (true) {
        if (cancel.isCancelled()) {
            const bool timedOut = cancel.isTimedOut();
            interrupt.timedOut = timedOut;
            interrupt.cancelled = !timedOut;
            return Result<WaveformStats>::failure(
                timedOut ? ErrorCode::ProbeFailed : ErrorCode::Cancelled,
                timedOut ? "Timed out generating waveform." : "Waveform generation cancelled."
            );
        }

        if (!eofReached && !hasPendingPacket) {
            const int readErr = av_read_frame(ctx.get(), pkt.get());
            if (readErr < 0) {
                if (readErr == AVERROR_EOF) {
                    eofReached = true;
                } else {
                    return Result<WaveformStats>::failure(
                        classifyAvError(readErr, interrupt),
                        "Failed reading audio packet: " + avErrorString(readErr)
                    );
                }
            } else if (pkt->stream_index != audioStreamIndex) {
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
            return Result<WaveformStats>::failure(
                ErrorCode::CorruptMedia,
                "Failed sending audio packet to decoder: " + avErrorString(sendErr)
            );
        }

        bool decoderEof = false;
        while (true) {
            if (cancel.isCancelled()) {
                const bool timedOut = cancel.isTimedOut();
                return Result<WaveformStats>::failure(
                    timedOut ? ErrorCode::ProbeFailed : ErrorCode::Cancelled,
                    timedOut ? "Timed out generating waveform." : "Waveform generation cancelled."
                );
            }
            const int recvErr = avcodec_receive_frame(dec.get(), frame.get());
            if (recvErr == AVERROR(EAGAIN)) {
                break;
            }
            if (recvErr == AVERROR_EOF) {
                decoderEof = true;
                break;
            }
            if (recvErr < 0) {
                return Result<WaveformStats>::failure(
                    ErrorCode::CorruptMedia,
                    "Failed decoding audio frame: " + avErrorString(recvErr)
                );
            }

            const auto convRes = convertFrame(frame.get());
            av_frame_unref(frame.get());
            if (!convRes.ok()) {
                return Result<WaveformStats>::failure(convRes.error->code, convRes.error->message);
            }
        }

        if (eofReached && (flushing && decoderEof)) {
            break;
        }
    }

    // Drain any buffered samples remaining inside libswresample.
    while (swr_get_delay(swr.get(), sampleRate) > 0) {
        if (cancel.isCancelled()) {
            const bool timedOut = cancel.isTimedOut();
            return Result<WaveformStats>::failure(
                timedOut ? ErrorCode::ProbeFailed : ErrorCode::Cancelled,
                timedOut ? "Timed out draining waveform resampler." : "Waveform generation cancelled."
            );
        }
        const int64_t delay = swr_get_delay(swr.get(), sampleRate);
        const int maxOut = static_cast<int>(std::max<int64_t>(1, delay + 32));
        resampledBuf.resize(static_cast<size_t>(maxOut) * static_cast<size_t>(uChannels));
        uint8_t *outPlanes[1] = {reinterpret_cast<uint8_t *>(resampledBuf.data())};
        const int converted = swr_convert(swr.get(), outPlanes, maxOut, nullptr, 0);
        if (converted <= 0) {
            break;
        }
        const auto consRes = consumeResampled(converted);
        if (!consRes.ok()) {
            return Result<WaveformStats>::failure(consRes.error->code, consRes.error->message);
        }
    }

    if (totalFrames == 0) {
        return Result<WaveformStats>::failure(
            ErrorCode::CorruptMedia,
            "Audio stream contained no decodable samples."
        );
    }

    for (auto &acc : accumulators) {
        const auto flushRes = acc.flushBucket(uChannels, runningBytes);
        if (!flushRes.ok()) {
            return Result<WaveformStats>::failure(flushRes.error->code, flushRes.error->message);
        }
    }

    if (cancel.isCancelled()) {
        const bool timedOut = cancel.isTimedOut();
        return Result<WaveformStats>::failure(
            timedOut ? ErrorCode::ProbeFailed : ErrorCode::Cancelled,
            timedOut ? "Timed out before saving waveform." : "Waveform generation cancelled before save."
        );
    }

    WaveformData data;
    data.sampleRate = static_cast<uint32_t>(sampleRate);
    data.channels = uChannels;
    data.totalFrames = totalFrames;
    data.levels.reserve(accumulators.size());
    for (auto &acc : accumulators) {
        data.levels.push_back(std::move(acc.level));
    }

    auto writeRes = writeWaveformSfpkAtomic(outputSfpkPath, data);
    if (!writeRes.ok()) {
        return writeRes;
    }
    if (onProgress) {
        onProgress(1.0f);
    }
    return writeRes;
}

}  // namespace studioflow::media::ffmpeg
