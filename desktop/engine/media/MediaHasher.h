#pragma once

#include "media/Interfaces.h"
#include "media/MediaTypes.h"

#include <cstdint>
#include <functional>
#include <string>

namespace studioflow::media {

inline constexpr int64_t kFastHashWindowBytes = 64 * 1024;  // 64 KiB each: head, middle, tail
inline constexpr int64_t kSha256ChunkBytes = 1024 * 1024;   // 1 MiB streaming buffer

// Computes a fast candidate hash (NOT proof of byte-for-byte identity):
// SHA-256(uint64_le sizeBytes || first 64 KiB || middle 64 KiB || last 64 KiB).
Result<std::string> computeFastHash(
    const std::string &utf8Path,
    const CancelToken &cancel = {}
);

// Computes authoritative full-file SHA-256 in bounded 1 MiB streaming chunks (lowercase hex).
Result<std::string> computeFullSha256(
    const std::string &utf8Path,
    const CancelToken &cancel = {},
    const std::function<void(float progress)> &onProgress = {}
);

}  // namespace studioflow::media
