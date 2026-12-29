#include "media/WaveformFormat.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

#include <array>
#include <cstring>
#include <limits>

namespace studioflow::media {

namespace {

std::array<uint32_t, 256> makeCrcTable() noexcept {
    std::array<uint32_t, 256> table{};
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t c = i;
        for (int j = 0; j < 8; ++j) {
            c = (c & 1U) ? (0xEDB88320U ^ (c >> 1)) : (c >> 1);
        }
        table[i] = c;
    }
    return table;
}

void writeU16Le(QByteArray &out, uint16_t v) {
    out.append(static_cast<char>(v & 0xFFU));
    out.append(static_cast<char>((v >> 8) & 0xFFU));
}

void writeU32Le(QByteArray &out, uint32_t v) {
    for (int i = 0; i < 4; ++i) {
        out.append(static_cast<char>((v >> (i * 8)) & 0xFFU));
    }
}

void writeU64Le(QByteArray &out, uint64_t v) {
    for (int i = 0; i < 8; ++i) {
        out.append(static_cast<char>((v >> (i * 8)) & 0xFFU));
    }
}

uint16_t readU16Le(const uint8_t *p) noexcept {
    return static_cast<uint16_t>(p[0]) | static_cast<uint16_t>(static_cast<uint16_t>(p[1]) << 8);
}

uint32_t readU32Le(const uint8_t *p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

uint64_t readU64Le(const uint8_t *p) noexcept {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) {
        v |= (static_cast<uint64_t>(p[i]) << (i * 8));
    }
    return v;
}

bool checkedMulU64(uint64_t a, uint64_t b, uint64_t &out) noexcept {
    if (a != 0 && b > std::numeric_limits<uint64_t>::max() / a) {
        return false;
    }
    out = a * b;
    return true;
}

bool checkedAddU64(uint64_t a, uint64_t b, uint64_t &out) noexcept {
    if (b > std::numeric_limits<uint64_t>::max() - a) {
        return false;
    }
    out = a + b;
    return true;
}

Result<void> validateHeaderParams(uint32_t sampleRate, uint32_t channels, uint32_t numLevels) {
    if (sampleRate < SfpkLimits::kMinSampleRate || sampleRate > SfpkLimits::kMaxSampleRate) {
        return Result<void>::failure(ErrorCode::CorruptMedia, "Invalid .sfpk sample rate.");
    }
    if (channels == 0 || channels > SfpkLimits::kMaxChannels) {
        return Result<void>::failure(ErrorCode::CorruptMedia, "Invalid .sfpk channel count.");
    }
    if (numLevels == 0 || numLevels > SfpkLimits::kMaxLevels) {
        return Result<void>::failure(ErrorCode::CorruptMedia, "Invalid .sfpk mipmap level count.");
    }
    return Result<void>::success();
}

}  // namespace

uint32_t computeCrc32(const uint8_t *data, size_t size, uint32_t seed) noexcept {
    static const auto table = makeCrcTable();
    uint32_t crc = seed;
    for (size_t i = 0; i < size; ++i) {
        crc = table[(crc ^ data[i]) & 0xFFU] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFU;
}

Result<QByteArray> encodeWaveformSfpk(const WaveformData &data) {
    const uint32_t numLevels = static_cast<uint32_t>(data.levels.size());
    if (const auto h = validateHeaderParams(data.sampleRate, data.channels, numLevels); !h.ok()) {
        return Result<QByteArray>::failure(h.error->code, h.error->message);
    }

    uint64_t payloadOffset = static_cast<uint64_t>(SfpkLimits::kHeaderSize) +
                             static_cast<uint64_t>(numLevels) * static_cast<uint64_t>(SfpkLimits::kLevelEntrySize);
    uint64_t totalSize = payloadOffset;
    uint32_t prevSpb = 0;

    std::vector<uint64_t> offsets;
    offsets.reserve(numLevels);

    for (const auto &lvl : data.levels) {
        if (lvl.samplesPerBucket == 0 || lvl.samplesPerBucket <= prevSpb) {
            return Result<QByteArray>::failure(
                ErrorCode::InvalidArgument,
                ".sfpk level samplesPerBucket must be positive and strictly increasing."
            );
        }
        if (lvl.bucketCount > SfpkLimits::kMaxBucketsPerLevel) {
            return Result<QByteArray>::failure(
                ErrorCode::InvalidArgument,
                ".sfpk level bucketCount exceeds safety limit."
            );
        }
        uint64_t expectedSamples = 0;
        if (!checkedMulU64(lvl.bucketCount, data.channels, expectedSamples) ||
            lvl.peaks.size() != expectedSamples) {
            return Result<QByteArray>::failure(
                ErrorCode::InvalidArgument,
                ".sfpk peak buffer size does not match bucketCount * channels."
            );
        }
        uint64_t levelBytes = 0;
        if (!checkedMulU64(expectedSamples, 4ULL, levelBytes) ||
            !checkedAddU64(totalSize, levelBytes, totalSize)) {
            return Result<QByteArray>::failure(ErrorCode::CorruptMedia, ".sfpk size overflow.");
        }
        offsets.push_back(totalSize - levelBytes);
        prevSpb = lvl.samplesPerBucket;
    }

    uint64_t finalSize = 0;
    if (!checkedAddU64(totalSize, SfpkLimits::kTrailerSize, finalSize) ||
        finalSize > SfpkLimits::kMaxFileSizeBytes) {
        return Result<QByteArray>::failure(
            ErrorCode::InvalidArgument,
            ".sfpk file exceeds maximum allowed size (256 MiB)."
        );
    }

    QByteArray out;
    out.reserve(static_cast<qsizetype>(finalSize));

    // Fixed 32-byte header.
    out.append(SfpkLimits::kMagic, 4);
    writeU32Le(out, SfpkLimits::kVersion);
    writeU32Le(out, data.sampleRate);
    writeU32Le(out, data.channels);
    writeU64Le(out, data.totalFrames);
    writeU32Le(out, numLevels);
    writeU32Le(out, 0U);  // reserved

    // Level table (24 bytes per entry).
    for (size_t i = 0; i < data.levels.size(); ++i) {
        writeU32Le(out, data.levels[i].samplesPerBucket);
        writeU32Le(out, 0U);  // reserved
        writeU64Le(out, data.levels[i].bucketCount);
        writeU64Le(out, offsets[i]);
    }

    // Payload region: interleaved int16 (min, max).
    for (const auto &lvl : data.levels) {
        for (const auto &p : lvl.peaks) {
            writeU16Le(out, static_cast<uint16_t>(p.minVal));
            writeU16Le(out, static_cast<uint16_t>(p.maxVal));
        }
    }

    // Trailer: IEEE 802.3 CRC-32 over header + level table + payload.
    const uint32_t crc = computeCrc32(
        reinterpret_cast<const uint8_t *>(out.constData()),
        static_cast<size_t>(out.size())
    );
    writeU32Le(out, crc);
    return Result<QByteArray>::success(std::move(out));
}

Result<WaveformData> decodeWaveformSfpk(const QByteArray &bytes) {
    const uint64_t size = static_cast<uint64_t>(bytes.size());
    if (size > SfpkLimits::kMaxFileSizeBytes) {
        return Result<WaveformData>::failure(
            ErrorCode::CorruptMedia,
            ".sfpk file exceeds maximum allowed size (256 MiB)."
        );
    }
    if (size < static_cast<uint64_t>(SfpkLimits::kHeaderSize + SfpkLimits::kTrailerSize)) {
        return Result<WaveformData>::failure(ErrorCode::CorruptMedia, ".sfpk file is truncated.");
    }

    const auto *raw = reinterpret_cast<const uint8_t *>(bytes.constData());
    if (std::memcmp(raw, SfpkLimits::kMagic, 4) != 0) {
        return Result<WaveformData>::failure(ErrorCode::CorruptMedia, "Invalid .sfpk magic bytes.");
    }

    const uint32_t version = readU32Le(raw + 4);
    if (version != SfpkLimits::kVersion) {
        return Result<WaveformData>::failure(
            ErrorCode::UnsupportedVersion,
            "Unsupported .sfpk version: " + std::to_string(version)
        );
    }

    const uint32_t sampleRate = readU32Le(raw + 8);
    const uint32_t channels = readU32Le(raw + 12);
    const uint64_t totalFrames = readU64Le(raw + 16);
    const uint32_t numLevels = readU32Le(raw + 24);
    const uint32_t headerReserved = readU32Le(raw + 28);

    if (headerReserved != 0) {
        return Result<WaveformData>::failure(ErrorCode::CorruptMedia, "Non-zero reserved .sfpk header field.");
    }
    if (const auto h = validateHeaderParams(sampleRate, channels, numLevels); !h.ok()) {
        return Result<WaveformData>::failure(h.error->code, h.error->message);
    }

    // Verify CRC-32 before parsing payload.
    const uint64_t payloadLimit = size - SfpkLimits::kTrailerSize;
    const uint32_t storedCrc = readU32Le(raw + payloadLimit);
    const uint32_t computedCrc = computeCrc32(raw, static_cast<size_t>(payloadLimit));
    if (storedCrc != computedCrc) {
        return Result<WaveformData>::failure(ErrorCode::CorruptMedia, ".sfpk CRC-32 checksum mismatch.");
    }

    const uint64_t tableEnd = static_cast<uint64_t>(SfpkLimits::kHeaderSize) +
                              static_cast<uint64_t>(numLevels) * static_cast<uint64_t>(SfpkLimits::kLevelEntrySize);
    if (tableEnd > payloadLimit) {
        return Result<WaveformData>::failure(ErrorCode::CorruptMedia, ".sfpk level table is truncated.");
    }

    WaveformData result;
    result.sampleRate = sampleRate;
    result.channels = channels;
    result.totalFrames = totalFrames;
    result.levels.reserve(numLevels);

    uint32_t prevSpb = 0;
    uint64_t expectedOffset = tableEnd;

    for (uint32_t i = 0; i < numLevels; ++i) {
        const uint8_t *entry = raw + SfpkLimits::kHeaderSize +
                               static_cast<size_t>(i) * SfpkLimits::kLevelEntrySize;
        const uint32_t spb = readU32Le(entry);
        const uint32_t reserved = readU32Le(entry + 4);
        const uint64_t bucketCount = readU64Le(entry + 8);
        const uint64_t dataOffset = readU64Le(entry + 16);

        if (reserved != 0 || spb == 0 || spb <= prevSpb) {
            return Result<WaveformData>::failure(ErrorCode::CorruptMedia, "Invalid .sfpk level descriptor.");
        }
        if (bucketCount > SfpkLimits::kMaxBucketsPerLevel) {
            return Result<WaveformData>::failure(ErrorCode::CorruptMedia, ".sfpk bucketCount exceeds limit.");
        }
        uint64_t samplePairs = 0;
        uint64_t levelBytes = 0;
        uint64_t levelEnd = 0;
        if (!checkedMulU64(bucketCount, channels, samplePairs) ||
            !checkedMulU64(samplePairs, 4ULL, levelBytes) ||
            !checkedAddU64(dataOffset, levelBytes, levelEnd)) {
            return Result<WaveformData>::failure(ErrorCode::CorruptMedia, ".sfpk offset/length overflow.");
        }
        if (dataOffset != expectedOffset || levelEnd > payloadLimit) {
            return Result<WaveformData>::failure(
                ErrorCode::CorruptMedia,
                ".sfpk level payload out of bounds or non-contiguous."
            );
        }

        WaveformLevel level;
        level.samplesPerBucket = spb;
        level.bucketCount = bucketCount;
        level.peaks.resize(static_cast<size_t>(samplePairs));
        const uint8_t *p = raw + dataOffset;
        for (size_t s = 0; s < static_cast<size_t>(samplePairs); ++s) {
            const uint16_t minBits = readU16Le(p + s * 4);
            const uint16_t maxBits = readU16Le(p + s * 4 + 2);
            level.peaks[s].minVal = static_cast<int16_t>(minBits);
            level.peaks[s].maxVal = static_cast<int16_t>(maxBits);
        }

        result.levels.push_back(std::move(level));
        expectedOffset = levelEnd;
        prevSpb = spb;
    }

    return Result<WaveformData>::success(std::move(result));
}

Result<WaveformStats> writeWaveformSfpkAtomic(const QString &filePath, const WaveformData &data) {
    const auto encoded = encodeWaveformSfpk(data);
    if (!encoded.ok()) {
        return Result<WaveformStats>::failure(encoded.error->code, encoded.error->message);
    }

    const QFileInfo info(filePath);
    QDir parent = info.dir();
    if (!parent.exists() && !parent.mkpath(QStringLiteral("."))) {
        return Result<WaveformStats>::failure(ErrorCode::IoError, "Failed to create waveform directory.");
    }

    QSaveFile save(filePath);
    if (!save.open(QIODevice::WriteOnly)) {
        return Result<WaveformStats>::failure(
            ErrorCode::IoError,
            "Failed to open .sfpk temp file: " + save.errorString().toStdString()
        );
    }
    if (save.write(*encoded.value) != encoded.value->size()) {
        save.cancelWriting();
        return Result<WaveformStats>::failure(ErrorCode::IoError, "Failed to write .sfpk data.");
    }
    if (!save.commit()) {
        return Result<WaveformStats>::failure(ErrorCode::IoError, "Failed to commit .sfpk file.");
    }

    WaveformStats stats;
    stats.sampleRate = data.sampleRate;
    stats.channels = data.channels;
    stats.totalFrames = data.totalFrames;
    stats.numLevels = static_cast<uint32_t>(data.levels.size());
    stats.fileSizeBytes = static_cast<uint64_t>(encoded.value->size());
    return Result<WaveformStats>::success(stats);
}

Result<WaveformData> readWaveformSfpkFile(const QString &filePath) {
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return Result<WaveformData>::failure(ErrorCode::IoError, "Failed to open .sfpk file.");
    }
    if (static_cast<uint64_t>(file.size()) > SfpkLimits::kMaxFileSizeBytes) {
        return Result<WaveformData>::failure(
            ErrorCode::CorruptMedia,
            ".sfpk file exceeds maximum allowed size (256 MiB)."
        );
    }
    return decodeWaveformSfpk(file.readAll());
}

}  // namespace studioflow::media
