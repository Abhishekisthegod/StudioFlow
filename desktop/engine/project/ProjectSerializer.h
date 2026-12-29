#pragma once

#include "timeline/Model.h"

#include <QByteArray>
#include <QJsonObject>
#include <QString>

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace studioflow::project {

inline constexpr int kCurrentSchemaVersion = 1;
inline constexpr const char *kEngineVersion = "0.1.0";

using timeline::Project;
using timeline::Result;

// Schema migration callback transforms a JSON root object from version N to N+1.
using MigrationFn = std::function<Result<QJsonObject>(const QJsonObject &)>;

class SchemaMigrator {
public:
    void registerMigration(int fromVersion, MigrationFn fn);
    Result<QJsonObject> migrateTo(const QJsonObject &root, int targetVersion = kCurrentSchemaVersion) const;

private:
    std::vector<std::pair<int, MigrationFn>> m_migrations;
};

// Serialization / deserialization with exact rational encoding and extra_fields preservation.
QJsonObject serializeProjectToJson(const Project &project, int schemaVersion = kCurrentSchemaVersion);
QByteArray serializeProjectToBytes(const Project &project, int schemaVersion = kCurrentSchemaVersion);

Result<Project> deserializeProjectFromJson(
    const QJsonObject &root,
    const SchemaMigrator *migrator = nullptr,
    int expectedSchemaVersion = kCurrentSchemaVersion
);
Result<Project> deserializeProjectFromBytes(
    const QByteArray &bytes,
    const SchemaMigrator *migrator = nullptr,
    int expectedSchemaVersion = kCurrentSchemaVersion
);

// Atomic file persistence using QSaveFile (temp file in same directory + safe replace).
Result<void> saveProjectAtomic(
    const QString &filePath,
    const Project &project,
    bool createBackupIfExisting = false
);
Result<Project> loadProjectFromFile(
    const QString &filePath,
    const SchemaMigrator *migrator = nullptr,
    int expectedSchemaVersion = kCurrentSchemaVersion
);

// Rotating autosave snapshots under autosaveDir.
Result<QString> writeAutosaveSnapshot(
    const QString &autosaveDir,
    const Project &project,
    int maxSnapshots = 5
);
std::vector<QString> listAutosaveSnapshots(const QString &autosaveDir);

// Lightweight crash-recovery session lockfile helper (.session.lock).
struct SessionLockInfo {
    qint64 pid = 0;
    QString createdAtUtc;
};

class SessionLock {
public:
    static Result<SessionLockInfo> read(const QString &lockFilePath);
    static Result<void> acquire(const QString &lockFilePath, qint64 pid = 0);
    static void release(const QString &lockFilePath);
};

}  // namespace studioflow::project
