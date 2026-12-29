#pragma once

#include <QJsonObject>

#include <optional>
#include <string>
#include <utility>

namespace studioflow::timeline {

using EntityId = std::string;

// Generates a lowercase RFC 4122 UUIDv4 string without braces.
EntityId generateId();

enum class ErrorCode {
    InvalidArgument,
    NotFound,
    AlreadyExists,
    Overlap,
    CycleDetected,
    InvalidTime,
    InvariantViolation,
    IoError,
    SchemaError,
    UnsupportedVersion,
};

struct EngineError {
    ErrorCode code = ErrorCode::InvalidArgument;
    std::string message;
};

template <typename T>
struct Result {
    std::optional<T> value;
    std::optional<EngineError> error;

    bool ok() const noexcept { return !error.has_value(); }
    explicit operator bool() const noexcept { return ok(); }

    static Result<T> success(T val) {
        return Result<T>{std::move(val), std::nullopt};
    }

    static Result<T> failure(ErrorCode code, std::string msg) {
        return Result<T>{std::nullopt, EngineError{code, std::move(msg)}};
    }
};

template <>
struct Result<void> {
    std::optional<EngineError> error;

    bool ok() const noexcept { return !error.has_value(); }
    explicit operator bool() const noexcept { return ok(); }

    static Result<void> success() {
        return Result<void>{std::nullopt};
    }

    static Result<void> failure(ErrorCode code, std::string msg) {
        return Result<void>{EngineError{code, std::move(msg)}};
    }
};

}  // namespace studioflow::timeline
