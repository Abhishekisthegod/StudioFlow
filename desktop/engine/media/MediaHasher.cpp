#include "media/MediaHasher.h"

#include "media/PathUtils.h"

#include <QByteArrayView>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>

#include <algorithm>
#include <vector>

namespace studioflow::media {

namespace {

void appendU64Le(QCryptographicHash &hash, uint64_t v) {
    char buf[8];
    for (int i = 0; i < 8; ++i) {
        buf[i] = static_cast<char>((v >> (i * 8)) & 0xFFU);
    }
    hash.addData(QByteArrayView(buf, 8));
}

Result<void> feedWindow(
    QFile &file,
    int64_t offset,
    int64_t length,
    QCryptographicHash &hash,
    const CancelToken &cancel
) {
    if (cancel.isCancelled()) {
        return Result<void>::failure(ErrorCode::Cancelled, "Fast hash cancelled.");
    }
    if (!file.seek(offset)) {
        return Result<void>::failure(ErrorCode::IoError, "Failed to seek while computing fast hash.");
    }
    std::vector<char> buffer(static_cast<size_t>(length));
    const qint64 readBytes = file.read(buffer.data(), static_cast<qint64>(length));
    if (readBytes < 0) {
        return Result<void>::failure(ErrorCode::IoError, "Failed to read while computing fast hash.");
    }
    hash.addData(QByteArrayView(buffer.data(), static_cast<qsizetype>(readBytes)));
    return Result<void>::success();
}

}  // namespace

Result<std::string> computeFastHash(const std::string &utf8Path, const CancelToken &cancel) {
    if (cancel.isCancelled()) {
        return Result<std::string>::failure(ErrorCode::Cancelled, "Fast hash cancelled.");
    }
    const QString openPath = toWinLongPath(normalizePathUtf8(utf8Path));
    QFile file(openPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return Result<std::string>::failure(
            ErrorCode::IoError,
            "Failed to open file for fast hash: " + file.errorString().toStdString()
        );
    }

    const int64_t size = static_cast<int64_t>(file.size());
    QCryptographicHash hash(QCryptographicHash::Sha256);
    appendU64Le(hash, static_cast<uint64_t>(std::max<int64_t>(0, size)));

    if (size <= kFastHashWindowBytes * 3) {
        const auto res = feedWindow(file, 0, size, hash, cancel);
        if (!res.ok()) {
            return Result<std::string>::failure(res.error->code, res.error->message);
        }
    } else {
        const int64_t midOffset = (size / 2) - (kFastHashWindowBytes / 2);
        const int64_t tailOffset = size - kFastHashWindowBytes;
        for (const int64_t offset : {int64_t{0}, midOffset, tailOffset}) {
            const auto res = feedWindow(file, offset, kFastHashWindowBytes, hash, cancel);
            if (!res.ok()) {
                return Result<std::string>::failure(res.error->code, res.error->message);
            }
        }
    }

    return Result<std::string>::success(hash.result().toHex().toStdString());
}

Result<std::string> computeFullSha256(
    const std::string &utf8Path,
    const CancelToken &cancel,
    const std::function<void(float progress)> &onProgress
) {
    if (cancel.isCancelled()) {
        return Result<std::string>::failure(ErrorCode::Cancelled, "SHA-256 cancelled.");
    }
    const QString openPath = toWinLongPath(normalizePathUtf8(utf8Path));
    QFile file(openPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return Result<std::string>::failure(
            ErrorCode::IoError,
            "Failed to open file for SHA-256: " + file.errorString().toStdString()
        );
    }

    const int64_t totalSize = static_cast<int64_t>(file.size());
    QCryptographicHash hash(QCryptographicHash::Sha256);
    std::vector<char> chunk(static_cast<size_t>(kSha256ChunkBytes));
    int64_t processed = 0;

    while (!file.atEnd()) {
        if (cancel.isCancelled()) {
            return Result<std::string>::failure(
                ErrorCode::Cancelled,
                cancel.isTimedOut() ? "SHA-256 timed out." : "SHA-256 cancelled."
            );
        }
        const qint64 n = file.read(chunk.data(), static_cast<qint64>(chunk.size()));
        if (n < 0) {
            return Result<std::string>::failure(ErrorCode::IoError, "Read error while computing SHA-256.");
        }
        if (n == 0) {
            break;
        }
        hash.addData(QByteArrayView(chunk.data(), static_cast<qsizetype>(n)));
        processed += static_cast<int64_t>(n);
        if (onProgress && totalSize > 0) {
            onProgress(static_cast<float>(static_cast<double>(processed) / static_cast<double>(totalSize)));
        }
    }

    if (onProgress) {
        onProgress(1.0f);
    }
    return Result<std::string>::success(hash.result().toHex().toStdString());
}

}  // namespace studioflow::media
