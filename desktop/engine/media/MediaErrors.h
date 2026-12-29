#pragma once

#include "common/CommonTypes.h"

#include <string>

namespace studioflow::media {

using common::EngineError;
using common::EntityId;
using common::ErrorCode;
using common::Result;

// Media-specific diagnostic sub-codes kept out of studioflow::common::ErrorCode.
enum class MediaDiagnosticCode {
    None,
    ZeroByteFile,
    UnreadableFile,
    DisguisedExtension,
    UnknownContainer,
    DirectoryNotAllowed,
    TimeoutExceeded,
    QueueFull,
    DuplicateDetected,
    CacheCorrupted,
    ModifiedOnDisk,
    SidecarFailed,
};

struct MediaError {
    ErrorCode code = ErrorCode::InvalidArgument;
    MediaDiagnosticCode diagnostic = MediaDiagnosticCode::None;
    std::string message;
};

template <typename T>
inline Result<T> makeMediaFailure(ErrorCode code, std::string message) {
    return Result<T>::failure(code, std::move(message));
}

inline Result<void> makeMediaVoidFailure(ErrorCode code, std::string message) {
    return Result<void>::failure(code, std::move(message));
}

}  // namespace studioflow::media
