#pragma once

#include "media/AssetRegistry.h"
#include "media/Interfaces.h"

#include <string>
#include <vector>

namespace studioflow::media {

enum class RelinkConfidence {
    Low,            // Filename match only (NEVER auto-apply)
    Medium,         // Filename + size match (requires user confirmation)
    CandidateHigh,  // sizeBytes + fastHash match (strong candidate; verify full SHA-256 before claiming identity)
    VerifiedExact,  // Authoritative full SHA-256 match
};

struct RelinkCandidate {
    EntityId assetId;
    std::string candidatePath;
    RelinkConfidence confidence = RelinkConfidence::Low;
    bool matchesRelativeHint = false;
    int64_t sizeBytes = 0;
    std::string fastHash;
    std::string fullSha256;

    bool isAutoEligible() const noexcept {
        return confidence == RelinkConfidence::VerifiedExact;
    }
};

struct AvailabilityCheckResult {
    EntityId assetId;
    MediaAvailability availability = MediaAvailability::Offline;
    MediaDiagnosticCode diagnostic = MediaDiagnosticCode::None;
    std::string message;
};

struct PrefixMapping {
    std::string oldPrefix;
    std::string newPrefix;
};

class RelinkService {
public:
    // Verifies availability of a single asset on disk (existence + size/fastHash/optional fullSha256 drift check).
    static AvailabilityCheckResult checkAssetAvailability(
        const AssetRecord &record,
        const std::string &projectBaseDirUtf8 = {},
        const CancelToken &cancel = {}
    );

    // Sweeps all assets in registry and updates availability statuses.
    static std::vector<AvailabilityCheckResult> verifyRegistry(
        AssetRegistry &registry,
        const std::string &projectBaseDirUtf8 = {},
        const CancelToken &cancel = {}
    );

    // Bounded-depth, cancellable scan of searchRootUtf8 returning ranked relink candidates for target.
    static Result<std::vector<RelinkCandidate>> findCandidates(
        const AssetRecord &target,
        const std::string &searchRootUtf8,
        int maxDepth = 6,
        const CancelToken &cancel = {}
    );

    // Computes replaced root prefix mapping from oldPath -> newPath (e.g. D:/Old/CamA/01.mov -> E:/New/CamA/01.mov).
    static std::optional<PrefixMapping> derivePrefixMapping(
        const std::string &oldPathUtf8,
        const std::string &newPathUtf8
    );

    // Applies a prefix mapping to a sibling path if it starts with mapping.oldPrefix.
    static std::optional<std::string> applyPrefixMapping(
        const std::string &siblingOldPathUtf8,
        const PrefixMapping &mapping
    );
};

}  // namespace studioflow::media
