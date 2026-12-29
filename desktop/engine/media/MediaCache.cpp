#include "media/MediaCache.h"

#include <QByteArrayView>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <algorithm>
#include <vector>

namespace studioflow::media {

std::string makeCacheKey(const CacheKeyParams &params) {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    const std::string canonical =
        params.sourceIdentity + "|" +
        std::to_string(params.sizeBytes) + "|" +
        std::to_string(params.mtimeUtcMs) + "|" +
        std::to_string(params.generatorVersion) + "|" +
        params.artifactKind + "|" +
        params.variantParams;
    hash.addData(QByteArrayView(canonical.data(), static_cast<qsizetype>(canonical.size())));
    return hash.result().toHex().toStdString();
}

MediaCache::MediaCache(MediaCacheConfig config)
    : m_config(std::move(config)) {
}

QString MediaCache::indexPath() const {
    return QDir(m_config.rootDir).filePath(QStringLiteral("cache_index.json"));
}

Result<void> MediaCache::ensureDirectories() {
    QDir root(m_config.rootDir);
    for (const char *sub : {"meta", "thumbs", "waveforms", "tmp"}) {
        if (!root.mkpath(QLatin1String(sub))) {
            return Result<void>::failure(
                ErrorCode::IoError,
                std::string("Failed to create cache subdirectory: ") + sub
            );
        }
    }
    return Result<void>::success();
}

void MediaCache::cleanupTempFiles() {
    QDir tmpDir(QDir(m_config.rootDir).filePath(QStringLiteral("tmp")));
    if (!tmpDir.exists()) {
        return;
    }
    for (const QString &name : tmpDir.entryList(QDir::Files)) {
        QFile::remove(tmpDir.filePath(name));
    }
}

QString MediaCache::artifactPath(
    const std::string &subdir,
    const std::string &key,
    const std::string &ext
) const {
    const QString suffix = ext.empty() ? QString() : QStringLiteral(".") + QString::fromStdString(ext);
    return QDir(m_config.rootDir)
        .filePath(QString::fromStdString(subdir) + QLatin1Char('/') + QString::fromStdString(key) + suffix);
}

void MediaCache::putMemory(const std::string &key, QByteArray data) {
    std::lock_guard lock(m_mutex);
    const uint64_t newSize = static_cast<uint64_t>(data.size());

    if (auto it = m_memMap.find(key); it != m_memMap.end()) {
        m_memUsedBytes -= static_cast<uint64_t>(it->second->data.size());
        m_memOrder.erase(it->second);
        m_memMap.erase(it);
    }

    if (newSize > m_config.maxMemoryBytes) {
        return;  // Single item exceeds total memory budget; do not store.
    }

    m_memOrder.push_front(MemoryEntry{key, std::move(data)});
    m_memMap.emplace(key, m_memOrder.begin());
    m_memUsedBytes += newSize;
    evictMemoryLocked();
}

std::optional<QByteArray> MediaCache::getMemory(const std::string &key) {
    std::lock_guard lock(m_mutex);
    auto it = m_memMap.find(key);
    if (it == m_memMap.end()) {
        return std::nullopt;
    }
    m_memOrder.splice(m_memOrder.begin(), m_memOrder, it->second);
    return it->second->data;
}

void MediaCache::removeMemory(const std::string &key) {
    std::lock_guard lock(m_mutex);
    auto it = m_memMap.find(key);
    if (it == m_memMap.end()) {
        return;
    }
    m_memUsedBytes -= static_cast<uint64_t>(it->second->data.size());
    m_memOrder.erase(it->second);
    m_memMap.erase(it);
}

uint64_t MediaCache::memoryBytesUsed() const {
    std::lock_guard lock(m_mutex);
    return m_memUsedBytes;
}

void MediaCache::evictMemoryLocked() {
    auto it = m_memOrder.end();
    while (m_memUsedBytes > m_config.maxMemoryBytes && !m_memOrder.empty()) {
        if (it == m_memOrder.begin()) {
            break;  // All remaining entries are pinned.
        }
        --it;
        if (m_pinned.contains(it->key)) {
            continue;
        }
        m_memUsedBytes -= static_cast<uint64_t>(it->data.size());
        m_memMap.erase(it->key);
        it = m_memOrder.erase(it);
    }
}

Result<QString> MediaCache::putDiskAtomic(
    const std::string &subdir,
    const std::string &key,
    const std::string &ext,
    const QByteArray &data
) {
    if (const auto dirRes = ensureDirectories(); !dirRes.ok()) {
        return Result<QString>::failure(dirRes.error->code, dirRes.error->message);
    }
    const QString fullPath = artifactPath(subdir, key, ext);
    QSaveFile save(fullPath);
    if (!save.open(QIODevice::WriteOnly)) {
        return Result<QString>::failure(
            ErrorCode::IoError,
            "Failed to open cache temp file: " + save.errorString().toStdString()
        );
    }
    if (save.write(data) != data.size()) {
        save.cancelWriting();
        return Result<QString>::failure(ErrorCode::IoError, "Failed to write cache entry.");
    }
    if (!save.commit()) {
        return Result<QString>::failure(ErrorCode::IoError, "Failed to commit cache entry.");
    }

    const QString relPath = QDir(m_config.rootDir).relativeFilePath(fullPath);
    {
        std::lock_guard lock(m_mutex);
        if (auto it = m_diskEntries.find(key); it != m_diskEntries.end()) {
            m_diskUsedBytes -= it->second.sizeBytes;
            m_diskEntries.erase(it);
        }
        const uint64_t size = static_cast<uint64_t>(data.size());
        m_diskEntries.emplace(
            key,
            DiskEntry{key, relPath.toStdString(), size, ++m_accessCounter}
        );
        m_diskUsedBytes += size;
        evictDiskLocked();
    }
    return Result<QString>::success(fullPath);
}

std::optional<QByteArray> MediaCache::getDisk(const std::string &key) {
    QString fullPath;
    {
        std::lock_guard lock(m_mutex);
        auto it = m_diskEntries.find(key);
        if (it == m_diskEntries.end()) {
            return std::nullopt;
        }
        it->second.lastAccessSeq = ++m_accessCounter;
        fullPath = QDir(m_config.rootDir).filePath(QString::fromStdString(it->second.relativePath));
    }

    QFile file(fullPath);
    if (!file.open(QIODevice::ReadOnly)) {
        evictDiskKey(key);
        return std::nullopt;
    }
    return file.readAll();
}

bool MediaCache::evictDiskKey(const std::string &key) {
    QString fullPath;
    {
        std::lock_guard lock(m_mutex);
        auto it = m_diskEntries.find(key);
        if (it == m_diskEntries.end()) {
            return false;
        }
        if (m_pinned.contains(key)) {
            return false;
        }
        fullPath = QDir(m_config.rootDir).filePath(QString::fromStdString(it->second.relativePath));
        m_diskUsedBytes -= it->second.sizeBytes;
        m_diskEntries.erase(it);
    }
    QFile::remove(fullPath);
    return true;
}

uint64_t MediaCache::diskBytesUsed() const {
    std::lock_guard lock(m_mutex);
    return m_diskUsedBytes;
}

void MediaCache::evictDiskLocked() {
    if (m_diskUsedBytes <= m_config.maxDiskBytes) {
        return;
    }
    std::vector<std::string> candidates;
    candidates.reserve(m_diskEntries.size());
    for (const auto &[key, entry] : m_diskEntries) {
        (void)entry;
        if (!m_pinned.contains(key)) {
            candidates.push_back(key);
        }
    }
    std::sort(candidates.begin(), candidates.end(), [this](const std::string &a, const std::string &b) {
        return m_diskEntries.at(a).lastAccessSeq < m_diskEntries.at(b).lastAccessSeq;
    });

    for (const auto &key : candidates) {
        if (m_diskUsedBytes <= m_config.maxDiskBytes) {
            break;
        }
        auto it = m_diskEntries.find(key);
        if (it == m_diskEntries.end()) {
            continue;
        }
        const QString fullPath =
            QDir(m_config.rootDir).filePath(QString::fromStdString(it->second.relativePath));
        QFile::remove(fullPath);
        m_diskUsedBytes -= it->second.sizeBytes;
        m_diskEntries.erase(it);
    }
}

void MediaCache::pin(const std::string &key) {
    std::lock_guard lock(m_mutex);
    m_pinned.insert(key);
}

void MediaCache::unpin(const std::string &key) {
    std::lock_guard lock(m_mutex);
    m_pinned.erase(key);
}

Result<void> MediaCache::saveIndex() {
    if (const auto dirRes = ensureDirectories(); !dirRes.ok()) {
        return dirRes;
    }
    QJsonArray arr;
    int64_t seq = 0;
    {
        std::lock_guard lock(m_mutex);
        seq = m_accessCounter;
        for (const auto &[key, entry] : m_diskEntries) {
            QJsonObject obj;
            obj.insert(QStringLiteral("key"), QString::fromStdString(key));
            obj.insert(QStringLiteral("path"), QString::fromStdString(entry.relativePath));
            obj.insert(QStringLiteral("size_bytes"), QString::number(entry.sizeBytes));
            obj.insert(QStringLiteral("seq"), QString::number(entry.lastAccessSeq));
            arr.append(obj);
        }
    }

    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("access_counter"), QString::number(seq));
    root.insert(QStringLiteral("entries"), arr);

    QSaveFile save(indexPath());
    if (!save.open(QIODevice::WriteOnly)) {
        return Result<void>::failure(ErrorCode::IoError, "Failed to save cache index.");
    }
    const QByteArray payload = QJsonDocument(root).toJson(QJsonDocument::Compact);
    if (save.write(payload) != payload.size() || !save.commit()) {
        save.cancelWriting();
        return Result<void>::failure(ErrorCode::IoError, "Failed to commit cache index.");
    }
    return Result<void>::success();
}

Result<void> MediaCache::loadIndex() {
    QFile file(indexPath());
    if (!file.open(QIODevice::ReadOnly)) {
        return Result<void>::success();  // Fresh empty cache.
    }
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject()) {
        return Result<void>::failure(ErrorCode::CorruptMedia, "Corrupt cache index JSON.");
    }
    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("version")).toInt(0) != 1) {
        return Result<void>::failure(ErrorCode::UnsupportedVersion, "Unsupported cache index version.");
    }

    std::lock_guard lock(m_mutex);
    m_diskEntries.clear();
    m_diskUsedBytes = 0;
    m_accessCounter = root.value(QStringLiteral("access_counter")).toString().toLongLong();

    for (const auto &v : root.value(QStringLiteral("entries")).toArray()) {
        if (!v.isObject()) {
            continue;
        }
        const QJsonObject obj = v.toObject();
        const std::string key = obj.value(QStringLiteral("key")).toString().toStdString();
        const std::string rel = obj.value(QStringLiteral("path")).toString().toStdString();
        const QString fullPath = QDir(m_config.rootDir).filePath(QString::fromStdString(rel));
        if (key.empty() || !QFileInfo::exists(fullPath)) {
            continue;
        }
        const uint64_t size = obj.value(QStringLiteral("size_bytes")).toString().toULongLong();
        const int64_t seq = obj.value(QStringLiteral("seq")).toString().toLongLong();
        m_diskEntries.emplace(key, DiskEntry{key, rel, size, seq});
        m_diskUsedBytes += size;
    }
    return Result<void>::success();
}

}  // namespace studioflow::media
