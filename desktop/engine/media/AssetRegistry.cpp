#include "media/AssetRegistry.h"

#include "media/PathUtils.h"

#include <mutex>

namespace studioflow::media {

namespace {

DerivedArtifactStatus &artifactSlot(AssetRecord &rec, DerivedArtifactKind kind) noexcept {
    switch (kind) {
    case DerivedArtifactKind::PosterThumbnail:
        return rec.posterThumbnail;
    case DerivedArtifactKind::Waveform:
        return rec.waveform;
    case DerivedArtifactKind::FullSha256:
        return rec.fullSha256;
    }
    return rec.posterThumbnail;
}

}  // namespace

void AssetRegistry::indexLocked(const AssetRecord &rec) {
    if (!rec.canonicalPath.empty()) {
        m_byPath[rec.canonicalPath] = rec.id;
    }
    if (rec.backendAssetId.has_value() && !rec.backendAssetId->empty()) {
        m_byBackendId[*rec.backendAssetId] = rec.id;
    }
    if (!rec.fingerprint.fastHash.empty()) {
        m_byFastHash[rec.fingerprint.fastHash].insert(rec.id);
    }
    if (!rec.fingerprint.fullSha256.empty()) {
        m_byFullSha256[rec.fingerprint.fullSha256].insert(rec.id);
    }
}

void AssetRegistry::unindexLocked(const AssetRecord &rec) {
    if (!rec.canonicalPath.empty()) {
        if (auto it = m_byPath.find(rec.canonicalPath); it != m_byPath.end() && it->second == rec.id) {
            m_byPath.erase(it);
        }
    }
    if (rec.backendAssetId.has_value()) {
        if (auto it = m_byBackendId.find(*rec.backendAssetId);
            it != m_byBackendId.end() && it->second == rec.id) {
            m_byBackendId.erase(it);
        }
    }
    if (!rec.fingerprint.fastHash.empty()) {
        if (auto it = m_byFastHash.find(rec.fingerprint.fastHash); it != m_byFastHash.end()) {
            it->second.erase(rec.id);
            if (it->second.empty()) {
                m_byFastHash.erase(it);
            }
        }
    }
    if (!rec.fingerprint.fullSha256.empty()) {
        if (auto it = m_byFullSha256.find(rec.fingerprint.fullSha256); it != m_byFullSha256.end()) {
            it->second.erase(rec.id);
            if (it->second.empty()) {
                m_byFullSha256.erase(it);
            }
        }
    }
}

void AssetRegistry::notify(const AssetRecord &snapshot) const {
    ChangeListener listener;
    {
        std::shared_lock lock(m_mutex);
        listener = m_onChanged;
    }
    if (listener) {
        listener(snapshot);
    }
}

Result<EntityId> AssetRegistry::add(AssetRecord record) {
    if (record.id.empty()) {
        record.id = common::generateId();
    }
    if (!record.canonicalPath.empty()) {
        record.canonicalPath = normalizePathUtf8(record.canonicalPath);
        if (record.uri.empty()) {
            record.uri = pathToFileUri(record.canonicalPath);
        }
        if (record.displayName.empty()) {
            record.displayName = extractFilenameUtf8(record.canonicalPath);
        }
    }

    AssetRecord snapshot;
    {
        std::unique_lock lock(m_mutex);
        if (m_assets.contains(record.id)) {
            return Result<EntityId>::failure(ErrorCode::AlreadyExists, "Asset id already exists in registry.");
        }
        indexLocked(record);
        snapshot = record;
        m_assets.emplace(record.id, std::move(record));
    }

    notify(snapshot);
    return Result<EntityId>::success(snapshot.id);
}

std::optional<AssetRecord> AssetRegistry::get(const EntityId &assetId) const {
    std::shared_lock lock(m_mutex);
    auto it = m_assets.find(assetId);
    if (it == m_assets.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::vector<AssetRecord> AssetRegistry::listAll() const {
    std::shared_lock lock(m_mutex);
    std::vector<AssetRecord> out;
    out.reserve(m_assets.size());
    for (const auto &[id, rec] : m_assets) {
        (void)id;
        out.push_back(rec);
    }
    return out;
}

size_t AssetRegistry::count() const {
    std::shared_lock lock(m_mutex);
    return m_assets.size();
}

std::optional<EntityId> AssetRegistry::findByPath(const std::string &pathUtf8) const {
    const std::string norm = normalizePathUtf8(pathUtf8);
    std::shared_lock lock(m_mutex);
    auto it = m_byPath.find(norm);
    return (it == m_byPath.end()) ? std::nullopt : std::optional<EntityId>(it->second);
}

std::optional<EntityId> AssetRegistry::findByBackendId(const EntityId &backendAssetId) const {
    std::shared_lock lock(m_mutex);
    auto it = m_byBackendId.find(backendAssetId);
    return (it == m_byBackendId.end()) ? std::nullopt : std::optional<EntityId>(it->second);
}

std::vector<EntityId> AssetRegistry::findCandidatesByFastHash(
    const std::string &fastHash,
    int64_t sizeBytes
) const {
    if (fastHash.empty()) {
        return {};
    }
    std::shared_lock lock(m_mutex);
    auto it = m_byFastHash.find(fastHash);
    if (it == m_byFastHash.end()) {
        return {};
    }
    std::vector<EntityId> candidates;
    for (const auto &id : it->second) {
        if (auto assetIt = m_assets.find(id); assetIt != m_assets.end()) {
            if (assetIt->second.fingerprint.sizeBytes == sizeBytes) {
                candidates.push_back(id);
            }
        }
    }
    return candidates;
}

std::vector<EntityId> AssetRegistry::findByFullSha256(const std::string &sha256) const {
    if (sha256.empty()) {
        return {};
    }
    std::shared_lock lock(m_mutex);
    auto it = m_byFullSha256.find(sha256);
    if (it == m_byFullSha256.end()) {
        return {};
    }
    return std::vector<EntityId>(it->second.begin(), it->second.end());
}

Result<void> AssetRegistry::updateLocation(
    const EntityId &assetId,
    const std::string &newPathUtf8,
    const std::string &newRelativeHint,
    MediaAvailability newAvailability
) {
    AssetRecord snapshot;
    {
        std::unique_lock lock(m_mutex);
        auto it = m_assets.find(assetId);
        if (it == m_assets.end()) {
            return Result<void>::failure(ErrorCode::NotFound, "Asset not found.");
        }
        unindexLocked(it->second);
        it->second.canonicalPath = normalizePathUtf8(newPathUtf8);
        it->second.uri = pathToFileUri(it->second.canonicalPath);
        it->second.relativeHint = newRelativeHint;
        it->second.availability = newAvailability;
        it->second.lastDiagnostic = MediaDiagnosticCode::None;
        it->second.lastError.clear();
        indexLocked(it->second);
        snapshot = it->second;
    }
    notify(snapshot);
    return Result<void>::success();
}

Result<void> AssetRegistry::updateAvailability(
    const EntityId &assetId,
    MediaAvailability availability,
    MediaDiagnosticCode diagnostic,
    const std::string &errorMessage
) {
    AssetRecord snapshot;
    {
        std::unique_lock lock(m_mutex);
        auto it = m_assets.find(assetId);
        if (it == m_assets.end()) {
            return Result<void>::failure(ErrorCode::NotFound, "Asset not found.");
        }
        it->second.availability = availability;
        it->second.lastDiagnostic = diagnostic;
        it->second.lastError = errorMessage;
        snapshot = it->second;
    }
    notify(snapshot);
    return Result<void>::success();
}

Result<void> AssetRegistry::updateMetadata(const EntityId &assetId, MediaMetadata metadata) {
    AssetRecord snapshot;
    {
        std::unique_lock lock(m_mutex);
        auto it = m_assets.find(assetId);
        if (it == m_assets.end()) {
            return Result<void>::failure(ErrorCode::NotFound, "Asset not found.");
        }
        it->second.metadata = std::move(metadata);
        snapshot = it->second;
    }
    notify(snapshot);
    return Result<void>::success();
}

Result<void> AssetRegistry::updateFullSha256(const EntityId &assetId, const std::string &sha256) {
    AssetRecord snapshot;
    {
        std::unique_lock lock(m_mutex);
        auto it = m_assets.find(assetId);
        if (it == m_assets.end()) {
            return Result<void>::failure(ErrorCode::NotFound, "Asset not found.");
        }
        unindexLocked(it->second);
        it->second.fingerprint.fullSha256 = sha256;
        indexLocked(it->second);
        snapshot = it->second;
    }
    notify(snapshot);
    return Result<void>::success();
}

Result<void> AssetRegistry::updateBackendAssetId(
    const EntityId &assetId,
    const EntityId &backendAssetId
) {
    AssetRecord snapshot;
    {
        std::unique_lock lock(m_mutex);
        auto it = m_assets.find(assetId);
        if (it == m_assets.end()) {
            return Result<void>::failure(ErrorCode::NotFound, "Asset not found.");
        }
        unindexLocked(it->second);
        it->second.backendAssetId = backendAssetId;
        indexLocked(it->second);
        snapshot = it->second;
    }
    notify(snapshot);
    return Result<void>::success();
}

Result<void> AssetRegistry::updateArtifactStatus(
    const EntityId &assetId,
    DerivedArtifactKind kind,
    DerivedArtifactStatus status
) {
    AssetRecord snapshot;
    {
        std::unique_lock lock(m_mutex);
        auto it = m_assets.find(assetId);
        if (it == m_assets.end()) {
            return Result<void>::failure(ErrorCode::NotFound, "Asset not found.");
        }
        artifactSlot(it->second, kind) = std::move(status);
        snapshot = it->second;
    }
    notify(snapshot);
    return Result<void>::success();
}

bool AssetRegistry::remove(const EntityId &assetId) {
    std::unique_lock lock(m_mutex);
    auto it = m_assets.find(assetId);
    if (it == m_assets.end()) {
        return false;
    }
    unindexLocked(it->second);
    m_assets.erase(it);
    return true;
}

void AssetRegistry::clear() {
    std::unique_lock lock(m_mutex);
    m_assets.clear();
    m_byPath.clear();
    m_byBackendId.clear();
    m_byFastHash.clear();
    m_byFullSha256.clear();
}

void AssetRegistry::setChangeListener(ChangeListener listener) {
    std::unique_lock lock(m_mutex);
    m_onChanged = std::move(listener);
}

}  // namespace studioflow::media
