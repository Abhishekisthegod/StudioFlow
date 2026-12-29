#pragma once

#include "timeline/Model.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace studioflow::commands {

using timeline::EntityId;
using timeline::Project;
using timeline::Result;
using timeline::TimeRange;

class IEditCommand {
public:
    virtual ~IEditCommand() = default;

    // Applies the mutation. If failure is returned, state must remain unchanged.
    virtual Result<void> execute(Project &project) = 0;

    // Reverts execute(). Must restore bit-identical prior state.
    virtual Result<void> undo(Project &project) = 0;

    virtual std::string label() const = 0;

    // Non-negative IDs allow adjacent commands with matching mergeId to coalesce.
    virtual int mergeId() const { return -1; }
    virtual bool tryMergeWith(const IEditCommand & /*next*/) { return false; }

    // Optional invalidation hints for snapshot/cache updates.
    virtual std::optional<EntityId> affectedSequenceId() const { return std::nullopt; }
    virtual std::vector<EntityId> affectedTrackIds() const { return {}; }
    virtual std::optional<TimeRange> affectedRange() const { return std::nullopt; }
};

class MacroCommand : public IEditCommand {
public:
    explicit MacroCommand(std::string label);

    void addExecuted(std::unique_ptr<IEditCommand> command);
    bool empty() const noexcept { return m_commands.empty(); }
    size_t size() const noexcept { return m_commands.size(); }

    Result<void> execute(Project &project) override;
    Result<void> undo(Project &project) override;
    std::string label() const override { return m_label; }
    std::optional<EntityId> affectedSequenceId() const override;
    std::vector<EntityId> affectedTrackIds() const override;
    std::optional<TimeRange> affectedRange() const override;

private:
    std::string m_label;
    std::vector<std::unique_ptr<IEditCommand>> m_commands;
    bool m_alreadyExecuted = true;
};

}  // namespace studioflow::commands
