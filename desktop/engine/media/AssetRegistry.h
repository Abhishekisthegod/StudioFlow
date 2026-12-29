#pragma once

#include "media/MediaTypes.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace studioflow::media {

// Thread-safe AssetRegistry keyed by immutable UUIDv4 AssetId.
// Rules:
// - File path / canonical URI is location only, never asset identity.
// - Fast hash returns CANDIDATE matches only (never proof of byte equality).
// - Full SHA-256 is authoritative content identity.
// - Primary availability and derived artifact statuses are stored independently.
class AssetRegistry {
public:
    using ChangeListener = std::function<void(const AssetRecord &)>;

    // Registers a new asset (assigns UUIDv4 id if empty). Fails with AlreadyExists if id exists.
    Result<EntityId> add(AssetRecord record);

    // Returns a value copy of the asset record (thread-safe snapshot).
    std::optional<AssetRecord> get(const EntityId &assetId) const;
    std::vector<AssetRecord> listAll() const;
    size_t count() const;

    // Lookups by location or hash indices.
    std::optional<EntityId> findByPath(const std::string &pathUtf8) const;
    std::optional<EntityId> findByBackendId(const EntityId &backendAssetId) const;
    // Fast-hash matches are CANDIDATES ONLY — callers must verify size/full SHA-256 before deduping.
    std::vector<EntityId> findCandidatesByFastHash(const std::string &fastHash, int64_t sizeBytes) const;
    std::vector<EntityId> findByFullSha256(const std::string &sha256) const;

    // Location & availability updates (AssetId never changes).
    Result<void> updateLocation(
        const EntityId &assetId,
        const std::string &newPathUtf8,
        const std::string &newRelativeHint,
        MediaAvailability newAvailability
    );
    Result<void> updateAvailability(
        const EntityId &assetId,
        MediaAvailability availability,
        MediaDiagnosticCode diagnostic = MediaDiagnosticCode::None,
        const std::string &errorMessage = {}
    );
    Result<void> updateMetadata(const EntityId &assetId, MediaMetadata metadata);
    Result<void> updateFullSha256(const EntityId &assetId, const std::string &sha256);
    Result<void> updateBackendAssetId(const EntityId &assetId, const EntityId &backendAssetId);
    Result<void> updateArtifactStatus(
        const EntityId &assetId,
        DerivedArtifactKind kind,
        DerivedArtifactStatus status
    );

    bool remove(const EntityId &assetId);
    void clear();

    void setChangeListener(ChangeListener listener);

private:
    void unindexLocked(const AssetRecord &rec);
    void indexLocked(const AssetRecord &rec);
    void notify(const AssetRecord &snapshot) const;

    mutable std::shared_mutex m_mutex;
    std::unordered_map<EntityId, AssetRecord> m_assets;
    std::unordered_map<std::string, EntityId> m_byPath;
    std::unordered_map<EntityId, EntityId> m_byBackendId;
    std::unordered_map<std::string, std::unordered_set<EntityId>> m_byFastHash;
    std::unordered_map<std::string, std::unordered_set<EntityId>> m_byFullSha256;
    ChangeListener m_onChanged;
};

}  // namespace studioflow::media
