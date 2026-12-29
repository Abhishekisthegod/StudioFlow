#pragma once

#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

class QNetworkReply;

namespace studioflow {

class BackendClient : public QObject {
    Q_OBJECT

public:
    explicit BackendClient(QUrl baseUrl, int timeoutMs = 10000, QObject *parent = nullptr);

    QUrl baseUrl() const;
    void setBaseUrl(const QUrl &url);

    int timeoutMs() const;
    void setTimeoutMs(int timeoutMs);

    void fetchHealth();
    void fetchProjects();
    void createProject(const QJsonObject &payload);
    void fetchAssets(const QString &projectId = {});
    void fetchJobs(const QString &projectId = {});
    void cancelJob(const QString &jobId);

signals:
    void healthReceived(const QVariantMap &health);
    void projectsReceived(const QVariantList &projects, int total);
    void projectCreated(const QVariantMap &project);
    void assetsReceived(const QVariantList &assets, int total);
    void jobsReceived(const QVariantList &jobs, int total);
    void jobCancelled(const QVariantMap &job);
    void requestFailed(const QString &context, const QString &message, int httpStatus);

private:
    QUrl buildApiUrl(const QString &path) const;
    QNetworkRequest makeRequest(const QUrl &url) const;
    static QString extractErrorMessage(const QByteArray &body, QNetworkReply *reply);
    void handleReplyError(const QString &context, QNetworkReply *reply, const QByteArray &body);

    QUrl m_baseUrl;
    int m_timeoutMs = 10000;
    QNetworkAccessManager m_network;
};

}  // namespace studioflow
