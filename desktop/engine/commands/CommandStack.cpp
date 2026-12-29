#include "commands/CommandStack.h"

#include "timeline/Validation.h"

#include <cstddef>
#include <unordered_set>

namespace studioflow::commands {

MacroCommand::MacroCommand(std::string label)
    : m_label(std::move(label)) {
}

void MacroCommand::addExecuted(std::unique_ptr<IEditCommand> command) {
    m_commands.push_back(std::move(command));
    m_alreadyExecuted = true;
}

Result<void> MacroCommand::execute(Project &project) {
    if (m_alreadyExecuted) {
        return Result<void>::success();
    }
    for (size_t i = 0; i < m_commands.size(); ++i) {
        const auto res = m_commands[i]->execute(project);
        if (!res.ok()) {
            // Unwind already-applied inner commands in reverse order.
            for (size_t j = i; j-- > 0;) {
                (void)m_commands[j]->undo(project);
            }
            return res;
        }
    }
    m_alreadyExecuted = true;
    return Result<void>::success();
}

Result<void> MacroCommand::undo(Project &project) {
    if (!m_alreadyExecuted) {
        return Result<void>::success();
    }
    for (size_t i = m_commands.size(); i-- > 0;) {
        const auto res = m_commands[i]->undo(project);
        if (!res.ok()) {
            // Best-effort restore of undone inner commands on unexpected undo failure.
            for (size_t j = i + 1; j < m_commands.size(); ++j) {
                (void)m_commands[j]->execute(project);
            }
            return res;
        }
    }
    m_alreadyExecuted = false;
    return Result<void>::success();
}

std::optional<EntityId> MacroCommand::affectedSequenceId() const {
    std::optional<EntityId> seqId;
    for (const auto &cmd : m_commands) {
        const auto id = cmd->affectedSequenceId();
        if (!id.has_value()) {
            continue;
        }
        if (!seqId.has_value()) {
            seqId = id;
        } else if (*seqId != *id) {
            return std::nullopt;  // Multiple sequences affected.
        }
    }
    return seqId;
}

std::vector<EntityId> MacroCommand::affectedTrackIds() const {
    std::unordered_set<EntityId> seen;
    std::vector<EntityId> ids;
    for (const auto &cmd : m_commands) {
        for (const auto &id : cmd->affectedTrackIds()) {
            if (seen.insert(id).second) {
                ids.push_back(id);
            }
        }
    }
    return ids;
}

std::optional<TimeRange> MacroCommand::affectedRange() const {
    std::optional<TimeRange> merged;
    for (const auto &cmd : m_commands) {
        const auto r = cmd->affectedRange();
        if (!r.has_value() || !r->isValid()) {
            continue;
        }
        const auto rEnd = r->end();
        if (!rEnd.has_value()) {
            continue;
        }
        if (!merged.has_value()) {
            merged = r;
            continue;
        }
        const auto mEnd = merged->end();
        if (!mEnd.has_value()) {
            continue;
        }
        const auto minStart = (r->start < merged->start) ? r->start : merged->start;
        const auto maxEnd = (*rEnd > *mEnd) ? *rEnd : *mEnd;
        const auto dur = time::RationalTime::sub(maxEnd, minStart);
        if (dur.has_value()) {
            merged = TimeRange{minStart, *dur};
        }
    }
    return merged;
}

CommandStack::CommandStack(size_t maxDepth)
    : m_maxDepth(maxDepth > 0 ? maxDepth : 1) {
}

Result<void> CommandStack::execute(std::unique_ptr<IEditCommand> cmd, Project &project) {
    if (cmd == nullptr) {
        return Result<void>::failure(timeline::ErrorCode::InvalidArgument, "Command must not be null.");
    }

    const auto execRes = cmd->execute(project);
    if (!execRes.ok()) {
        return execRes;
    }

    if (inTransaction()) {
        // Defer whole-project invariant validation until outermost commit so multi-step edits
        // (e.g. insert asset + insert clip, or reorder clips) can pass through intermediate states.
        m_transactionStack.back().executedCommands.push_back(std::move(cmd));
        return Result<void>::success();
    }

    const auto report = timeline::validateProject(project);
    if (!report.isValid()) {
        (void)cmd->undo(project);
        return Result<void>::failure(
            timeline::ErrorCode::InvariantViolation,
            "Command violated project invariants: " + report.summary()
        );
    }

    commitToHistory(std::move(cmd));
    notifyChanged(*m_history[m_cursor - 1]);
    return Result<void>::success();
}

Result<void> CommandStack::undo(Project &project) {
    if (inTransaction()) {
        return Result<void>::failure(
            timeline::ErrorCode::InvalidArgument,
            "Cannot undo while a transaction is active."
        );
    }
    if (m_cursor == 0) {
        return Result<void>::failure(timeline::ErrorCode::InvalidArgument, "Nothing to undo.");
    }

    IEditCommand *cmd = m_history[m_cursor - 1].get();
    const auto res = cmd->undo(project);
    if (!res.ok()) {
        return res;
    }
    --m_cursor;
    notifyChanged(*cmd);
    return Result<void>::success();
}

Result<void> CommandStack::redo(Project &project) {
    if (inTransaction()) {
        return Result<void>::failure(
            timeline::ErrorCode::InvalidArgument,
            "Cannot redo while a transaction is active."
        );
    }
    if (m_cursor >= m_history.size()) {
        return Result<void>::failure(timeline::ErrorCode::InvalidArgument, "Nothing to redo.");
    }

    IEditCommand *cmd = m_history[m_cursor].get();
    const auto res = cmd->execute(project);
    if (!res.ok()) {
        return res;
    }
    ++m_cursor;
    notifyChanged(*cmd);
    return Result<void>::success();
}

std::string CommandStack::undoLabel() const {
    if (m_cursor == 0 || inTransaction()) {
        return {};
    }
    return m_history[m_cursor - 1]->label();
}

std::string CommandStack::redoLabel() const {
    if (m_cursor >= m_history.size() || inTransaction()) {
        return {};
    }
    return m_history[m_cursor]->label();
}

void CommandStack::clear() {
    m_history.clear();
    m_cursor = 0;
    m_savedIndex = 0;
    m_transactionStack.clear();
}

void CommandStack::beginTransaction(std::string label) {
    m_transactionStack.push_back(ActiveTransaction{std::move(label), {}});
}

Result<void> CommandStack::commitTransaction(Project &project) {
    if (m_transactionStack.empty()) {
        return Result<void>::failure(timeline::ErrorCode::InvalidArgument, "No active transaction.");
    }

    ActiveTransaction tx = std::move(m_transactionStack.back());
    m_transactionStack.pop_back();

    if (tx.executedCommands.empty()) {
        return Result<void>::success();
    }

    // Build a MacroCommand owning the already-executed inner commands.
    auto macro = std::make_unique<MacroCommand>(std::move(tx.label));
    for (auto &inner : tx.executedCommands) {
        macro->addExecuted(std::move(inner));
    }

    if (!m_transactionStack.empty()) {
        // Nested transaction folds into its parent transaction without finalizing yet.
        m_transactionStack.back().executedCommands.push_back(std::move(macro));
        return Result<void>::success();
    }

    const auto report = timeline::validateProject(project);
    if (!report.isValid()) {
        (void)macro->undo(project);
        return Result<void>::failure(
            timeline::ErrorCode::InvariantViolation,
            "Transaction violated project invariants: " + report.summary()
        );
    }

    commitToHistory(std::move(macro));
    notifyChanged(*m_history[m_cursor - 1]);
    return Result<void>::success();
}

Result<void> CommandStack::rollbackTransaction(Project &project) {
    if (m_transactionStack.empty()) {
        return Result<void>::failure(timeline::ErrorCode::InvalidArgument, "No active transaction.");
    }

    ActiveTransaction tx = std::move(m_transactionStack.back());
    m_transactionStack.pop_back();

    Result<void> lastError = Result<void>::success();
    for (size_t i = tx.executedCommands.size(); i-- > 0;) {
        const auto res = tx.executedCommands[i]->undo(project);
        if (!res.ok()) {
            lastError = res;
        }
    }
    return lastError;
}

void CommandStack::commitToHistory(std::unique_ptr<IEditCommand> cmd) {
    // Discard redo tail if executing after undo.
    if (m_cursor < m_history.size()) {
        if (m_savedIndex > static_cast<int64_t>(m_cursor)) {
            m_savedIndex = -1;
        }
        m_history.resize(m_cursor);
    }

    // Coalesce contiguous compatible edits, but never merge across the saved boundary.
    if (m_mergeEnabled && m_cursor > 0 && static_cast<int64_t>(m_cursor) != m_savedIndex) {
        IEditCommand *prev = m_history[m_cursor - 1].get();
        if (prev->mergeId() >= 0 && prev->mergeId() == cmd->mergeId() && prev->tryMergeWith(*cmd)) {
            return;
        }
    }

    m_history.push_back(std::move(cmd));
    ++m_cursor;

    if (m_history.size() > m_maxDepth) {
        const size_t overflow = m_history.size() - m_maxDepth;
        m_history.erase(m_history.begin(), m_history.begin() + static_cast<ptrdiff_t>(overflow));
        m_cursor = m_history.size();
        if (m_savedIndex >= 0) {
            m_savedIndex -= static_cast<int64_t>(overflow);
            if (m_savedIndex < 0) {
                m_savedIndex = -1;
            }
        }
    }
}

void CommandStack::notifyChanged(const IEditCommand &cmd) {
    if (m_onChanged) {
        m_onChanged(cmd);
    }
}

TransactionScope::TransactionScope(CommandStack &stack, Project &project, std::string label)
    : m_stack(stack)
    , m_project(project) {
    m_stack.beginTransaction(std::move(label));
}

TransactionScope::~TransactionScope() {
    if (!m_finished) {
        (void)m_stack.rollbackTransaction(m_project);
    }
}

Result<void> TransactionScope::commit() {
    if (m_finished) {
        return Result<void>::failure(timeline::ErrorCode::InvalidArgument, "Transaction already finished.");
    }
    m_finished = true;
    return m_stack.commitTransaction(m_project);
}

void TransactionScope::rollback() {
    if (m_finished) {
        return;
    }
    m_finished = true;
    (void)m_stack.rollbackTransaction(m_project);
}

}  // namespace studioflow::commands
