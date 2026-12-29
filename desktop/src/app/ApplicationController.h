#pragma once

#include "app/AppConfig.h"
#include "network/BackendClient.h"

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

namespace studioflow {

class ApplicationController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString backendUrl READ backendUrl WRITE setBackendUrl NOTIFY backendUrlChanged)
    Q_PROPERTY(bool backendConnected READ backendConnected NOTIFY backendStatusChanged)
    Q_PROPERTY(QString backendStatusText READ backendStatusText NOTIFY backendStatusChanged)
    Q_PROPERTY(QString backendVersion READ backendVersion NOTIFY backendStatusChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(QVariantList projects READ projects NOTIFY projectsChanged)
    Q_PROPERTY(int totalProjects READ totalProjects NOTIFY projectsChanged)
    Q_PROPERTY(QVariantList assets READ assets NOTIFY assetsChanged)
    Q_PROPERTY(int totalAssets READ totalAssets NOTIFY assetsChanged)
    Q_PROPERTY(QVariantList jobs READ jobs NOTIFY jobsChanged)
    Q_PROPERTY(int totalJobs READ totalJobs NOTIFY jobsChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

public:
    explicit ApplicationController(const AppConfig &config, QObject *parent = nullptr);

    QString backendUrl() const;
    void setBackendUrl(const QString &urlString);

    bool backendConnected() const;
    QString backendStatusText() const;
    QString backendVersion() const;
    QString lastError() const;

    QVariantList projects() const;
    int totalProjects() const;

    QVariantList assets() const;
    int totalAssets() const;

    QVariantList jobs() const;
    int totalJobs() const;

    bool busy() const;

    Q_INVOKABLE void refreshAll();
    Q_INVOKABLE void checkHealth();
    Q_INVOKABLE void createProject(
        const QString &name,
        const QString &clientName,
        const QString &resolution,
        double frameRate
    );
    Q_INVOKABLE void cancelJob(const QString &jobId);
    Q_INVOKABLE void clearError();

signals:
    void backendUrlChanged();
    void backendStatusChanged();
    void lastErrorChanged();
    void projectsChanged();
    void assetsChanged();
    void jobsChanged();
    void busyChanged();

private:
    void setLastError(const QString &message);
    void setBusyCount(int delta);

    BackendClient m_client;
    bool m_backendConnected = false;
    QString m_backendStatusText = QStringLiteral("Connecting...");
    QString m_backendVersion;
    QString m_lastError;

    QVariantList m_projects;
    int m_totalProjects = 0;

    QVariantList m_assets;
    int m_totalAssets = 0;

    QVariantList m_jobs;
    int m_totalJobs = 0;

    int m_inFlightRequests = 0;
};

}  // namespace studioflow
