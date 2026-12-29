#pragma once

#include "common/CommonTypes.h"

// Re-export shared common types into studioflow::timeline for backward compatibility with M1.
namespace studioflow::timeline {

using common::EngineError;
using common::EntityId;
using common::ErrorCode;
using common::Result;
using common::generateId;

}  // namespace studioflow::timeline
