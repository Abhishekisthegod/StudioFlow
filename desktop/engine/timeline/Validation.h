#pragma once

#include "timeline/Model.h"

#include <string>
#include <vector>

namespace studioflow::timeline {

struct ValidationIssue {
    ErrorCode code = ErrorCode::InvariantViolation;
    std::string entityId;
    std::string message;
};

struct ValidationReport {
    std::vector<ValidationIssue> issues;

    bool isValid() const noexcept { return issues.empty(); }
    std::string summary() const;
};

ValidationReport validateTrack(const Track &track, const Project *ownerProject = nullptr);
ValidationReport validateSequence(const Sequence &sequence, const Project *ownerProject = nullptr);
ValidationReport validateProject(const Project &project);

// True if adding/updating references causes a cycle in nested Sequence MediaRefs.
bool hasSequenceCycle(const Project &project);

}  // namespace studioflow::timeline
