#pragma once

#include "media/MediaTypes.h"

#include <cstdint>
#include <span>
#include <string>

namespace studioflow::media {

// Magic-byte container detection (does not trust file extension alone).
ContainerKind sniffContainerMagic(std::span<const uint8_t> headerBytes) noexcept;

// Maps container enum to human-readable name.
std::string containerKindName(ContainerKind kind);

// Validates existence, regular-file status, readability, size > 0, and container signature/extension.
Result<ValidationResult> validateMediaFile(const std::string &utf8Path);

}  // namespace studioflow::media
