#include "media/MediaValidator.h"

#include "media/PathUtils.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>

#include <algorithm>
#include <array>
#include <cstring>
#include <initializer_list>

namespace studioflow::media {

namespace {

bool startsWith(std::span<const uint8_t> data, std::initializer_list<uint8_t> prefix) noexcept {
    if (data.size() < prefix.size()) {
        return false;
    }
    return std::equal(prefix.begin(), prefix.end(), data.begin());
}

bool matchAt(std::span<const uint8_t> data, size_t offset, const char *ascii, size_t len) noexcept {
    if (data.size() < offset + len) {
        return false;
    }
    return std::memcmp(data.data() + offset, ascii, len) == 0;
}

bool isExtensionCompatible(ContainerKind detected, const std::string &ext) noexcept {
    switch (detected) {
    case ContainerKind::Mp4:
        return ext == ".mp4" || ext == ".m4v" || ext == ".m4a" || ext == ".mov";
    case ContainerKind::Mov:
        return ext == ".mov" || ext == ".mp4" || ext == ".m4v";
    case ContainerKind::Mkv:
        return ext == ".mkv";
    case ContainerKind::Webm:
        return ext == ".webm" || ext == ".mkv";
    case ContainerKind::Wav:
        return ext == ".wav" || ext == ".bwf";
    case ContainerKind::Flac:
        return ext == ".flac";
    case ContainerKind::Mp3:
        return ext == ".mp3";
    case ContainerKind::Mxf:
        return ext == ".mxf";
    case ContainerKind::Png:
        return ext == ".png";
    case ContainerKind::Jpeg:
        return ext == ".jpg" || ext == ".jpeg";
    case ContainerKind::Tiff:
        return ext == ".tif" || ext == ".tiff";
    case ContainerKind::Webp:
        return ext == ".webp";
    case ContainerKind::Unknown:
        return false;
    }
    return false;
}

bool isAllowedExtension(const std::string &ext) noexcept {
    static constexpr const char *kAllowed[] = {
        ".mp4", ".m4v", ".m4a", ".mov", ".mkv", ".webm",
        ".wav", ".bwf", ".flac", ".mp3", ".mxf",
        ".png", ".jpg", ".jpeg", ".tif", ".tiff", ".webp",
    };
    for (const char *item : kAllowed) {
        if (ext == item) {
            return true;
        }
    }
    return false;
}

}  // namespace

ContainerKind sniffContainerMagic(std::span<const uint8_t> h) noexcept {
    // ISO Base Media File Format (MP4 / QuickTime MOV): 'ftyp' at offset 4.
    if (matchAt(h, 4, "ftyp", 4)) {
        if (matchAt(h, 8, "qt  ", 4)) {
            return ContainerKind::Mov;
        }
        return ContainerKind::Mp4;
    }
    // QuickTime legacy atoms without ftyp ('moov', 'mdat', 'wide', 'free').
    if (matchAt(h, 4, "moov", 4) || matchAt(h, 4, "wide", 4) || matchAt(h, 4, "free", 4)) {
        return ContainerKind::Mov;
    }

    // EBML (Matroska / WebM): 1A 45 DF A3.
    if (startsWith(h, {0x1A, 0x45, 0xDF, 0xA3})) {
        // Look for "webm" DocType string inside header window.
        for (size_t i = 4; i + 4 <= h.size() && i < 64; ++i) {
            if (std::memcmp(h.data() + i, "webm", 4) == 0) {
                return ContainerKind::Webm;
            }
        }
        return ContainerKind::Mkv;
    }

    // RIFF WAVE / WEBP.
    if (matchAt(h, 0, "RIFF", 4) && matchAt(h, 8, "WAVE", 4)) {
        return ContainerKind::Wav;
    }
    if (matchAt(h, 0, "RIFF", 4) && matchAt(h, 8, "WEBP", 4)) {
        return ContainerKind::Webp;
    }

    // FLAC.
    if (matchAt(h, 0, "fLaC", 4)) {
        return ContainerKind::Flac;
    }

    // MP3 (ID3v2 tag or MPEG audio frame sync 0xFF 0xE0+).
    if (matchAt(h, 0, "ID3", 3)) {
        return ContainerKind::Mp3;
    }
    if (h.size() >= 2 && h[0] == 0xFF && (h[1] & 0xE0) == 0xE0 && (h[1] & 0x18) != 0x08 && (h[1] & 0x06) != 0x00) {
        return ContainerKind::Mp3;
    }

    // MXF SMPTE universal label prefix: 06 0E 2B 34 02 05 01 01.
    if (startsWith(h, {0x06, 0x0E, 0x2B, 0x34, 0x02, 0x05, 0x01, 0x01})) {
        return ContainerKind::Mxf;
    }

    // PNG.
    if (startsWith(h, {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A})) {
        return ContainerKind::Png;
    }

    // JPEG.
    if (startsWith(h, {0xFF, 0xD8, 0xFF})) {
        return ContainerKind::Jpeg;
    }

    // TIFF (little-endian II*0 or big-endian MM0*).
    if (startsWith(h, {0x49, 0x49, 0x2A, 0x00}) || startsWith(h, {0x4D, 0x4D, 0x00, 0x2A})) {
        return ContainerKind::Tiff;
    }

    return ContainerKind::Unknown;
}

std::string containerKindName(ContainerKind kind) {
    switch (kind) {
    case ContainerKind::Unknown: return "unknown";
    case ContainerKind::Mp4: return "mp4";
    case ContainerKind::Mov: return "mov";
    case ContainerKind::Mkv: return "mkv";
    case ContainerKind::Webm: return "webm";
    case ContainerKind::Wav: return "wav";
    case ContainerKind::Flac: return "flac";
    case ContainerKind::Mp3: return "mp3";
    case ContainerKind::Mxf: return "mxf";
    case ContainerKind::Png: return "png";
    case ContainerKind::Jpeg: return "jpeg";
    case ContainerKind::Tiff: return "tiff";
    case ContainerKind::Webp: return "webp";
    }
    return "unknown";
}

Result<ValidationResult> validateMediaFile(const std::string &utf8Path) {
    const std::string canonical = normalizePathUtf8(utf8Path);
    if (canonical.empty()) {
        return Result<ValidationResult>::failure(ErrorCode::InvalidArgument, "Media path must not be empty.");
    }

    const QString openPath = toWinLongPath(canonical);
    const QFileInfo info(openPath);

    if (!info.exists()) {
        return Result<ValidationResult>::failure(
            ErrorCode::MediaOffline,
            "Media file does not exist: " + canonical
        );
    }
    if (info.isDir()) {
        return Result<ValidationResult>::failure(
            ErrorCode::InvalidArgument,
            "Path is a directory, not a media file: " + canonical
        );
    }
    if (!info.isReadable()) {
        return Result<ValidationResult>::failure(
            ErrorCode::IoError,
            "Media file is not readable: " + canonical
        );
    }

    const int64_t sizeBytes = static_cast<int64_t>(info.size());
    if (sizeBytes <= 0) {
        return Result<ValidationResult>::failure(
            ErrorCode::CorruptMedia,
            "Media file is empty (0 bytes): " + canonical
        );
    }

    QFile file(openPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return Result<ValidationResult>::failure(
            ErrorCode::IoError,
            "Failed to open media file: " + file.errorString().toStdString()
        );
    }

    std::array<uint8_t, 64> header{};
    const qint64 readCount = file.read(reinterpret_cast<char *>(header.data()), static_cast<qint64>(header.size()));
    file.close();

    if (readCount <= 0) {
        return Result<ValidationResult>::failure(
            ErrorCode::IoError,
            "Failed to read media file header: " + canonical
        );
    }

    const std::string ext = extractLowerExtension(canonical);
    const ContainerKind detected = sniffContainerMagic(
        std::span<const uint8_t>(header.data(), static_cast<size_t>(readCount))
    );

    if (detected == ContainerKind::Unknown) {
        const std::string msg = isAllowedExtension(ext)
            ? ("File extension '" + ext + "' does not match any supported container signature.")
            : ("Unsupported media format: '" + (ext.empty() ? std::string("<no extension>") : ext) + "'.");
        return Result<ValidationResult>::failure(ErrorCode::UnsupportedFormat, msg);
    }

    ValidationResult out;
    out.canonicalPath = canonical;
    out.uri = pathToFileUri(canonical);
    out.sizeBytes = sizeBytes;
    out.mtimeUtcMs = static_cast<int64_t>(info.lastModified().toMSecsSinceEpoch());
    out.detectedContainer = detected;

    if (!ext.empty() && !isExtensionCompatible(detected, ext)) {
        out.diagnostic = MediaDiagnosticCode::DisguisedExtension;
        out.message = "Detected container '" + containerKindName(detected) + "' differs from extension '" + ext + "'.";
    }

    return Result<ValidationResult>::success(std::move(out));
}

}  // namespace studioflow::media
