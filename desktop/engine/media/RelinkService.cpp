#include "media/RelinkService.h"

#include "media/MediaHasher.h"
#include "media/PathUtils.h"

#include <QDir>
#include <QFileInfo>

#include <algorithm>
#include <queue>

namespace studioflow::media {

namespace {

bool fileMatchesRecordedContent(
    const std::string &pathUtf8,
    const MediaFingerprint &expected,
    bool verifyFullSha,
    const CancelToken &cancel,
    bool &outModified
) {
    outModified = false;
    const QFileInfo info(toWinLongPath(pathUtf8));
    if (!info.exists() || !info.isFile() || !info.isReadable()) {
        return false;
    }
    const int64_t actualSize = static_cast<int64_t>(info.size());
    if (expected.sizeBytes > 0 && actualSize != expected.sizeBytes) {
        outModified = true;
        return true;
    }
    if (!expected.fastHash.empty()) {
        const auto fh = computeFastHash(pathUtf8, cancel);
        if (!fh.ok()) {
            return false;
        }
        if (*fh.value != expected.fastHash) {
            outModified = true;
            return true;
        }
    }
    if (verifyFullSha && !expected.fullSha256.empty()) {
        const auto sha = computeFullSha256(pathUtf8, cancel);
        if (!sha.ok()) {
            return false;
        }
        if (*sha.value != expected.fullSha256) {
            outModified = true;
            return true;
        }
    }
    return true;
}

std::string toLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : static_cast<char>(c);
    });
    return s;
}

int confidenceRank(RelinkConfidence c) noexcept {
    switch (c) {
    case RelinkConfidence::VerifiedExact: return 4;
    case RelinkConfidence::CandidateHigh: return 3;
    case RelinkConfidence::Medium: return 2;
    case RelinkConfidence::Low: return 1;
    }
    return 0;
}

}  // namespace

AvailabilityCheckResult RelinkService::checkAssetAvailability(
    const AssetRecord &record,
    const std::string &projectBaseDirUtf8,
    const CancelToken &cancel
) {
    AvailabilityCheckResult res;
    res.assetId = record.id;

    if (cancel.isCancelled()) {
        res.availability = record.availability;
        res.diagnostic = MediaDiagnosticCode::TimeoutExceeded;
        res.message = "Availability check cancelled.";
        return res;
    }

    std::string candidate = record.canonicalPath;
    if (!candidate.empty()) {
        const QFileInfo origInfo(toWinLongPath(candidate));
        if (!origInfo.exists() && !projectBaseDirUtf8.empty() && !record.relativeHint.empty()) {
            const std::string relCandidate = resolveRelativeHint(projectBaseDirUtf8, record.relativeHint);
            if (QFileInfo::exists(toWinLongPath(relCandidate))) {
                candidate = relCandidate;
            }
        }
    }

    if (!candidate.empty() && QFileInfo::exists(toWinLongPath(candidate))) {
        const QFileInfo info(toWinLongPath(candidate));
        if (!info.isFile() || !info.isReadable()) {
            res.availability = MediaAvailability::Error;
            res.diagnostic = MediaDiagnosticCode::UnreadableFile;
            res.message = "Media file is not readable: " + candidate;
            return res;
        }
        bool modified = false;
        const bool ok = fileMatchesRecordedContent(candidate, record.fingerprint, false, cancel, modified);
        if (!ok) {
            res.availability = MediaAvailability::Error;
            res.diagnostic = MediaDiagnosticCode::UnreadableFile;
            res.message = "Failed to verify media file fingerprint.";
            return res;
        }
        if (modified) {
            res.availability = MediaAvailability::ModifiedOnDisk;
            res.diagnostic = MediaDiagnosticCode::ModifiedOnDisk;
            res.message = "Source file size or fast hash changed on disk; asset identity preserved.";
            return res;
        }
        res.availability = MediaAvailability::Online;
        return res;
    }

    if (!record.proxyPath.empty() && QFileInfo::exists(toWinLongPath(record.proxyPath))) {
        res.availability = MediaAvailability::ProxyOnly;
        res.message = "Original media offline; proxy file available.";
        return res;
    }

    res.availability = MediaAvailability::Offline;
    res.message = "Media file missing: " + record.canonicalPath;
    return res;
}

std::vector<AvailabilityCheckResult> RelinkService::verifyRegistry(
    AssetRegistry &registry,
    const std::string &projectBaseDirUtf8,
    const CancelToken &cancel
) {
    const auto all = registry.listAll();
    std::vector<AvailabilityCheckResult> results;
    results.reserve(all.size());
    for (const auto &rec : all) {
        if (cancel.isCancelled()) {
            break;
        }
        AvailabilityCheckResult check = checkAssetAvailability(rec, projectBaseDirUtf8, cancel);
        (void)registry.updateAvailability(rec.id, check.availability, check.diagnostic, check.message);
        results.push_back(std::move(check));
    }
    return results;
}

Result<std::vector<RelinkCandidate>> RelinkService::findCandidates(
    const AssetRecord &target,
    const std::string &searchRootUtf8,
    int maxDepth,
    const CancelToken &cancel
) {
    const std::string normRoot = normalizePathUtf8(searchRootUtf8);
    if (normRoot.empty() || !QFileInfo(toWinLongPath(normRoot)).isDir()) {
        return Result<std::vector<RelinkCandidate>>::failure(
            ErrorCode::InvalidArgument,
            "Relink search root must be an existing directory."
        );
    }

    const std::string targetNameLower = toLowerAscii(
        target.displayName.empty() ? extractFilenameUtf8(target.canonicalPath) : target.displayName
    );
    const std::string normHint = normalizePathUtf8(target.relativeHint);

    struct DirItem {
        QString path;
        int depth = 0;
    };
    std::queue<DirItem> queue;
    queue.push({toWinLongPath(normRoot), 0});

    std::vector<RelinkCandidate> candidates;

    while (!queue.empty()) {
        if (cancel.isCancelled()) {
            return Result<std::vector<RelinkCandidate>>::failure(
                ErrorCode::Cancelled,
                "Relink search cancelled."
            );
        }

        DirItem current = std::move(queue.front());
        queue.pop();

        QDir dir(current.path);
        const QFileInfoList entries = dir.entryInfoList(
            QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Readable,
            QDir::Name
        );

        for (const QFileInfo &entry : entries) {
            if (cancel.isCancelled()) {
                return Result<std::vector<RelinkCandidate>>::failure(
                    ErrorCode::Cancelled,
                    "Relink search cancelled."
                );
            }
            if (entry.isDir()) {
                if (current.depth < maxDepth) {
                    queue.push({entry.absoluteFilePath(), current.depth + 1});
                }
                continue;
            }

            const std::string candidatePath = normalizePathUtf8(entry.absoluteFilePath().toUtf8().toStdString());
            const int64_t candidateSize = static_cast<int64_t>(entry.size());
            const std::string candidateNameLower = toLowerAscii(extractFilenameUtf8(candidatePath));

            const bool nameMatch = !targetNameLower.empty() && candidateNameLower == targetNameLower;
            const bool sizeMatch = target.fingerprint.sizeBytes > 0 && candidateSize == target.fingerprint.sizeBytes;

            if (!nameMatch && !sizeMatch) {
                continue;
            }

            RelinkCandidate cand;
            cand.assetId = target.id;
            cand.candidatePath = candidatePath;
            cand.sizeBytes = candidateSize;
            cand.matchesRelativeHint = !normHint.empty() &&
                                       candidatePath.size() >= normHint.size() &&
                                       candidatePath.ends_with(normHint);

            if (sizeMatch && !target.fingerprint.fastHash.empty()) {
                const auto fh = computeFastHash(candidatePath, cancel);
                if (!fh.ok()) {
                    if (fh.error->code == ErrorCode::Cancelled) {
                        return Result<std::vector<RelinkCandidate>>::failure(
                            ErrorCode::Cancelled,
                            fh.error->message
                        );
                    }
                    continue;
                }
                cand.fastHash = *fh.value;
                if (cand.fastHash == target.fingerprint.fastHash) {
                    cand.confidence = RelinkConfidence::CandidateHigh;
                    if (!target.fingerprint.fullSha256.empty()) {
                        const auto sha = computeFullSha256(candidatePath, cancel);
                        if (!sha.ok()) {
                            if (sha.error->code == ErrorCode::Cancelled) {
                                return Result<std::vector<RelinkCandidate>>::failure(
                                    ErrorCode::Cancelled,
                                    sha.error->message
                                );
                            }
                            continue;
                        }
                        cand.fullSha256 = *sha.value;
                        if (cand.fullSha256 == target.fingerprint.fullSha256) {
                            cand.confidence = RelinkConfidence::VerifiedExact;
                        } else {
                            // Fast hash collided with different bytes: downgrade explicitly!
                            cand.confidence = nameMatch ? RelinkConfidence::Medium : RelinkConfidence::Low;
                        }
                    }
                    candidates.push_back(std::move(cand));
                    continue;
                }
            }

            if (nameMatch && sizeMatch) {
                cand.confidence = RelinkConfidence::Medium;
                candidates.push_back(std::move(cand));
            } else if (nameMatch) {
                cand.confidence = RelinkConfidence::Low;
                candidates.push_back(std::move(cand));
            }
        }
    }

    std::sort(candidates.begin(), candidates.end(), [](const RelinkCandidate &a, const RelinkCandidate &b) {
        if (confidenceRank(a.confidence) != confidenceRank(b.confidence)) {
            return confidenceRank(a.confidence) > confidenceRank(b.confidence);
        }
        if (a.matchesRelativeHint != b.matchesRelativeHint) {
            return a.matchesRelativeHint;
        }
        return a.candidatePath < b.candidatePath;
    });

    return Result<std::vector<RelinkCandidate>>::success(std::move(candidates));
}

std::optional<PrefixMapping> RelinkService::derivePrefixMapping(
    const std::string &oldPathUtf8,
    const std::string &newPathUtf8
) {
    const std::string oldNorm = normalizePathUtf8(oldPathUtf8);
    const std::string newNorm = normalizePathUtf8(newPathUtf8);
    if (oldNorm.empty() || newNorm.empty()) {
        return std::nullopt;
    }

    // Walk backward matching identical path segments from filename upward.
    size_t oldIdx = oldNorm.size();
    size_t newIdx = newNorm.size();
    size_t matchedSegments = 0;

    while (oldIdx > 0 && newIdx > 0) {
        const size_t oldSlash = oldNorm.rfind('/', oldIdx - 1);
        const size_t newSlash = newNorm.rfind('/', newIdx - 1);
        const size_t oldStart = (oldSlash == std::string::npos) ? 0 : oldSlash + 1;
        const size_t newStart = (newSlash == std::string::npos) ? 0 : newSlash + 1;

        const std::string oldSeg = oldNorm.substr(oldStart, oldIdx - oldStart);
        const std::string newSeg = newNorm.substr(newStart, newIdx - newStart);

#ifdef Q_OS_WIN
        if (toLowerAscii(oldSeg) != toLowerAscii(newSeg)) {
            break;
        }
#else
        if (oldSeg != newSeg) {
            break;
        }
#endif
        ++matchedSegments;
        oldIdx = (oldSlash == std::string::npos) ? 0 : oldSlash;
        newIdx = (newSlash == std::string::npos) ? 0 : newSlash;
    }

    if (matchedSegments == 0 || oldIdx == 0 || newIdx == 0) {
        return std::nullopt;
    }

    return PrefixMapping{oldNorm.substr(0, oldIdx), newNorm.substr(0, newIdx)};
}

std::optional<std::string> RelinkService::applyPrefixMapping(
    const std::string &siblingOldPathUtf8,
    const PrefixMapping &mapping
) {
    const std::string norm = normalizePathUtf8(siblingOldPathUtf8);
    if (norm.empty() || mapping.oldPrefix.empty()) {
        return std::nullopt;
    }
    const bool matches =
#ifdef Q_OS_WIN
        norm.size() > mapping.oldPrefix.size() &&
        toLowerAscii(norm.substr(0, mapping.oldPrefix.size())) == toLowerAscii(mapping.oldPrefix) &&
        norm[mapping.oldPrefix.size()] == '/';
#else
        norm.size() > mapping.oldPrefix.size() &&
        norm.compare(0, mapping.oldPrefix.size(), mapping.oldPrefix) == 0 &&
        norm[mapping.oldPrefix.size()] == '/';
#endif
    if (!matches) {
        return std::nullopt;
    }
    return normalizePathUtf8(mapping.newPrefix + norm.substr(mapping.oldPrefix.size()));
}

}  // namespace studioflow::media
