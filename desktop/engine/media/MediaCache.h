#pragma once

#include "media/MediaTypes.h"

#include <QByteArray>
#include <QString>

#include <cstdint>
#include <list>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace studioflow::media {

struct CacheKeyParams {
    // Prefer full SHA-256 once known; fall back to fastHash + sizeBytes + mtimeUtcMs prior to completion.
    std::string sourceIdentity;
    int64_t sizeBytes = 0;
    int64_t mtimeUtcMs = 0;
    int generatorVersion = 1;
    std::string artifactKind;   // e.g. "thumb", "waveform", "meta"
    std::string variantParams;  // e.g. "stream=0;spb=64,512" or "h=180;t=1001/24000"
};

// Returns deterministic lowercase hex SHA-256 cache key.
std::string makeCacheKey(const CacheKeyParams &params);

struct MediaCacheConfig {
    QString rootDir;
    uint64_t maxMemoryBytes = 256ULL * 1024ULL * 1024ULL;  // 256 MiB
    uint64_t maxDiskBytes = 2ULL * 1024ULL * 1024ULL * 1024ULL;  // 2 GiB
};

// Two-tier bounded LRU media cache (in-memory + disk under rootDir/meta|thumbs|waveforms|tmp).
class MediaCache {
public:
    explicit MediaCache(MediaCacheConfig config);

    Result<void> ensureDirectories();
    void cleanupTempFiles();

    // Artifact path under rootDir/<subdir>/<key>.<ext>.
    QString artifactPath(const std::string &subdir, const std::string &key, const std::string &ext) const;

    // Memory LRU operations.
    void putMemory(const std::string &key, QByteArray data);
    std::optional<QByteArray> getMemory(const std::string &key);
    void removeMemory(const std::string &key);
    uint64_t memoryBytesUsed() const;

    // Disk LRU operations (atomic QSaveFile write + persistent cache_index.json).
    Result<QString> putDiskAtomic(
        const std::string &subdir,
        const std::string &key,
        const std::string &ext,
        const QByteArray &data
    );
    std::optional<QByteArray> getDisk(const std::string &key);
    bool evictDiskKey(const std::string &key);
    uint64_t diskBytesUsed() const;

    // Pinning protects active-session entries from eviction.
    void pin(const std::string &key);
    void unpin(const std::string &key);

    Result<void> saveIndex();
    Result<void> loadIndex();

private:
    struct MemoryEntry {
        std::string key;
        QByteArray data;
    };

    struct DiskEntry {
        std::string key;
        std::string relativePath;
        uint64_t sizeBytes = 0;
        int64_t lastAccessSeq = 0;
    };

    void evictMemoryLocked();
    void evictDiskLocked();
    QString indexPath() const;

    MediaCacheConfig m_config;
    mutable std::mutex m_mutex;

    std::list<MemoryEntry> m_memOrder;  // front = most recently used
    std::unordered_map<std::string, std::list<MemoryEntry>::iterator> m_memMap;
    uint64_t m_memUsedBytes = 0;

    std::unordered_map<std::string, DiskEntry> m_diskEntries;
    uint64_t m_diskUsedBytes = 0;
    int64_t m_accessCounter = 0;

    std::unordered_set<std::string> m_pinned;
};

}  // namespace studioflow::media
