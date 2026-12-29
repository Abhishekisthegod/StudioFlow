#include "app/ApplicationController.h"

#include <QJsonObject>
#include <QUrl>

namespace studioflow {

ApplicationController::ApplicationController(const AppConfig &config, QObject *parent)
    : QObject(parent)
    , m_client(config.backendBaseUrl, config.requestTimeoutMs, this) {
    connect(&m_client, &BackendClient::healthReceived, this, [this](const QVariantMap &health) {
        setBusyCount(-1);
        const QString status = health.value(QStringLiteral("status")).toString();
        m_backendConnected = (status == QStringLiteral("ok"));
        m_backendVersion = health.value(QStringLiteral("version")).toString();
        m_backendStatusText = m_backendConnected
            ? QStringLiteral("Connected")
            : QStringLiteral("Degraded (%1)").arg(status);
        setLastError({});
        emit backendStatusChanged();
    });

    connect(&m_client, &BackendClient::projectsReceived, this, [this](const QVariantList &items, int total) {
        setBusyCount(-1);
        m_projects = items;
        m_totalProjects = total;
        emit projectsChanged();
    });

    connect(&m_client, &BackendClient::projectCreated, this, [this](const QVariantMap &) {
        setBusyCount(-1);
        setLastError({});
        setBusyCount(1);
        m_client.fetchProjects();
    });

    connect(&m_client, &BackendClient::assetsReceived, this, [this](const QVariantList &items, int total) {
        setBusyCount(-1);
        m_assets = items;
        m_totalAssets = total;
        emit assetsChanged();
    });

    connect(&m_client, &BackendClient::jobsReceived, this, [this](const QVariantList &items, int total) {
        setBusyCount(-1);
        m_jobs = items;
        m_totalJobs = total;
        emit jobsChanged();
    });

    connect(&m_client, &BackendClient::jobCancelled, this, [this](const QVariantMap &) {
        setBusyCount(-1);
        setLastError({});
        setBusyCount(1);
        m_client.fetchJobs();
    });

    connect(
        &m_client,
        &BackendClient::requestFailed,
        this,
        [this](const QString &context, const QString &message, int httpStatus) {
            setBusyCount(-1);
            if (context == QStringLiteral("health")) {
                m_backendConnected = false;
                m_backendStatusText = QStringLiteral("Offline");
                m_backendVersion.clear();
                emit backendStatusChanged();
            }
            const QString statusSuffix = httpStatus > 0
                ? QStringLiteral(" [HTTP %1]").arg(httpStatus)
                : QString();
            setLastError(QStringLiteral("%1 failed%2: %3").arg(context, statusSuffix, message));
        }
    );
}

QString ApplicationController::backendUrl() const {
    return m_client.baseUrl().toString();
}

void ApplicationController::setBackendUrl(const QString &urlString) {
    QString error;
    const QUrl normalized = AppConfig::normalizeBaseUrl(QUrl(urlString.trimmed()), &error);
    if (!normalized.isValid()) {
        setLastError(error);
        return;
    }
    if (normalized == m_client.baseUrl()) {
        return;
    }
    m_client.setBaseUrl(normalized);
    emit backendUrlChanged();
    refreshAll();
}

bool ApplicationController::backendConnected() const {
    return m_backendConnected;
}

QString ApplicationController::backendStatusText() const {
    return m_backendStatusText;
}

QString ApplicationController::backendVersion() const {
    return m_backendVersion;
}

QString ApplicationController::lastError() const {
    return m_lastError;
}

QVariantList ApplicationController::projects() const {
    return m_projects;
}

int ApplicationController::totalProjects() const {
    return m_totalProjects;
}

QVariantList ApplicationController::assets() const {
    return m_assets;
}

int ApplicationController::totalAssets() const {
    return m_totalAssets;
}

QVariantList ApplicationController::jobs() const {
    return m_jobs;
}

int ApplicationController::totalJobs() const {
    return m_totalJobs;
}

bool ApplicationController::busy() const {
    return m_inFlightRequests > 0;
}

void ApplicationController::refreshAll() {
    setBusyCount(4);
    m_client.fetchHealth();
    m_client.fetchProjects();
    m_client.fetchAssets();
    m_client.fetchJobs();
}

void ApplicationController::checkHealth() {
    setBusyCount(1);
    m_client.fetchHealth();
}

void ApplicationController::createProject(
    const QString &name,
    const QString &clientName,
    const QString &resolution,
    double frameRate
) {
    if (name.trimmed().isEmpty()) {
        setLastError(QStringLiteral("Project name is required."));
        return;
    }
    QJsonObject payload;
    payload.insert(QStringLiteral("name"), name.trimmed());
    if (!clientName.trimmed().isEmpty()) {
        payload.insert(QStringLiteral("client_name"), clientName.trimmed());
    }
    payload.insert(QStringLiteral("resolution"), resolution.trimmed().isEmpty()
                                                     ? QStringLiteral("3840x2160")
                                                     : resolution.trimmed());
    payload.insert(QStringLiteral("frame_rate"), frameRate > 0.0 ? frameRate : 24.0);
    setBusyCount(1);
    m_client.createProject(payload);
}

void ApplicationController::cancelJob(const QString &jobId) {
    if (jobId.trimmed().isEmpty()) {
        return;
    }
    setBusyCount(1);
    m_client.cancelJob(jobId.trimmed());
}

void ApplicationController::clearError() {
    setLastError({});
}

void ApplicationController::setLastError(const QString &message) {
    if (m_lastError == message) {
        return;
    }
    m_lastError = message;
    emit lastErrorChanged();
}

void ApplicationController::setBusyCount(int delta) {
    const bool wasBusy = busy();
    m_inFlightRequests = qMax(0, m_inFlightRequests + delta);
    if (wasBusy != busy()) {
        emit busyChanged();
    }
}

}  // namespace studioflow
