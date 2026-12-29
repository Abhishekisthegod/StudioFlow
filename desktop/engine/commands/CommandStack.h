#pragma once

#include "commands/IEditCommand.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace studioflow::commands {

class CommandStack {
public:
    using ChangeCallback = std::function<void(const IEditCommand &cmd)>;

    explicit CommandStack(size_t maxDepth = 500);

    // Executes cmd against project, validates project invariants (rolling back if invalid),
    // and records cmd in undo history (or inside the active transaction).
    Result<void> execute(std::unique_ptr<IEditCommand> cmd, Project &project);

    bool canUndo() const noexcept { return m_cursor > 0 && !inTransaction(); }
    bool canRedo() const noexcept { return m_cursor < m_history.size() && !inTransaction(); }

    Result<void> undo(Project &project);
    Result<void> redo(Project &project);

    std::string undoLabel() const;
    std::string redoLabel() const;

    size_t size() const noexcept { return m_history.size(); }
    size_t cursor() const noexcept { return m_cursor; }

    // Dirty/save cursor management.
    void markSaved() noexcept { m_savedIndex = static_cast<int64_t>(m_cursor); }
    bool isDirty() const noexcept { return m_savedIndex != static_cast<int64_t>(m_cursor); }

    void setMergeEnabled(bool enabled) noexcept { m_mergeEnabled = enabled; }
    bool mergeEnabled() const noexcept { return m_mergeEnabled; }

    void clear();

    // Compound transactions (supports nesting; only outermost commit pushes one MacroCommand).
    void beginTransaction(std::string label);
    Result<void> commitTransaction(Project &project);
    Result<void> rollbackTransaction(Project &project);
    bool inTransaction() const noexcept { return !m_transactionStack.empty(); }

    void setChangeCallback(ChangeCallback cb) { m_onChanged = std::move(cb); }

private:
    void commitToHistory(std::unique_ptr<IEditCommand> cmd);
    void notifyChanged(const IEditCommand &cmd);

    size_t m_maxDepth = 500;
    std::vector<std::unique_ptr<IEditCommand>> m_history;
    size_t m_cursor = 0;
    int64_t m_savedIndex = 0;
    bool m_mergeEnabled = true;

    struct ActiveTransaction {
        std::string label;
        std::vector<std::unique_ptr<IEditCommand>> executedCommands;
    };
    std::vector<ActiveTransaction> m_transactionStack;
    ChangeCallback m_onChanged;
};

// RAII guard: rolls back automatically if destroyed before commit() succeeds.
class TransactionScope {
public:
    TransactionScope(CommandStack &stack, Project &project, std::string label);
    ~TransactionScope();

    TransactionScope(const TransactionScope &) = delete;
    TransactionScope &operator=(const TransactionScope &) = delete;

    Result<void> commit();
    void rollback();

private:
    CommandStack &m_stack;
    Project &m_project;
    bool m_finished = false;
};

}  // namespace studioflow::commands
