#pragma once

#include "media/MediaTypes.h"

#include <QByteArray>
#include <QString>

#include <cstdint>
#include <vector>

namespace studioflow::media {

// .sfpk v1 binary format constants (little-endian).
namespace SfpkLimits {
inline constexpr char kMagic[4] = {'S', 'F', 'P', 'K'};
inline constexpr uint32_t kVersion = 1;
inline constexpr uint32_t kHeaderSize = 32;
inline constexpr uint32_t kLevelEntrySize = 24;
inline constexpr uint32_t kTrailerSize = 4;  // IEEE 802.3 CRC-32

inline constexpr uint64_t kMaxFileSizeBytes = 256ULL * 1024ULL * 1024ULL;  // 256 MiB
inline constexpr uint32_t kMaxChannels = 32;
inline constexpr uint32_t kMaxLevels = 16;
inline constexpr uint64_t kMaxBucketsPerLevel = 16ULL * 1024ULL * 1024ULL;  // 2^24
inline constexpr uint32_t kMinSampleRate = 1;
inline constexpr uint32_t kMaxSampleRate = 768'000;
}  // namespace SfpkLimits

struct PeakSample {
    int16_t minVal = 0;
    int16_t maxVal = 0;

    bool operator==(const PeakSample &other) const = default;
};

struct WaveformLevel {
    uint32_t samplesPerBucket = 64;
    uint64_t bucketCount = 0;
    // Interleaved [bucket][channel] -> size == bucketCount * channels.
    std::vector<PeakSample> peaks;
};

struct WaveformData {
    uint32_t sampleRate = 48000;
    uint32_t channels = 2;
    uint64_t totalFrames = 0;
    std::vector<WaveformLevel> levels;
};

// IEEE 802.3 CRC-32 (poly 0xEDB88320).
uint32_t computeCrc32(const uint8_t *data, size_t size, uint32_t seed = 0xFFFFFFFFU) noexcept;

// Encodes/decodes .sfpk v1 with full bounds, version, truncation, overlap, and CRC-32 validation.
Result<QByteArray> encodeWaveformSfpk(const WaveformData &data);
Result<WaveformData> decodeWaveformSfpk(const QByteArray &bytes);

// Atomic file persistence via QSaveFile.
Result<WaveformStats> writeWaveformSfpkAtomic(const QString &filePath, const WaveformData &data);
Result<WaveformData> readWaveformSfpkFile(const QString &filePath);

}  // namespace studioflow::media
