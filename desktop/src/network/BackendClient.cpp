#include "network/BackendClient.h"

#include "app/AppConfig.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrlQuery>
#include <QVariant>

namespace studioflow {

BackendClient::BackendClient(QUrl baseUrl, int timeoutMs, QObject *parent)
    : QObject(parent)
    , m_baseUrl(AppConfig::normalizeBaseUrl(baseUrl))
    , m_timeoutMs(timeoutMs) {
}

QUrl BackendClient::baseUrl() const {
    return m_baseUrl;
}

void BackendClient::setBaseUrl(const QUrl &url) {
    const QUrl normalized = AppConfig::normalizeBaseUrl(url);
    if (normalized.isValid()) {
        m_baseUrl = normalized;
    }
}

int BackendClient::timeoutMs() const {
    return m_timeoutMs;
}

void BackendClient::setTimeoutMs(int timeoutMs) {
    m_timeoutMs = qBound(AppConfig::kMinTimeoutMs, timeoutMs, AppConfig::kMaxTimeoutMs);
}

QUrl BackendClient::buildApiUrl(const QString &path) const {
    QUrl url = m_baseUrl;
    QString fullPath = url.path();
    fullPath += QStringLiteral("/api/v1");
    if (!path.startsWith(QLatin1Char('/'))) {
        fullPath += QLatin1Char('/');
    }
    fullPath += path;
    url.setPath(fullPath);
    return url;
}

QNetworkRequest BackendClient::makeRequest(const QUrl &url) const {
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setRawHeader("Accept", "application/json");
    request.setTransferTimeout(m_timeoutMs);
    return request;
}

QString BackendClient::extractErrorMessage(const QByteArray &body, QNetworkReply *reply) {
    const QJsonDocument doc = QJsonDocument::fromJson(body);
    if (doc.isObject()) {
        const QJsonObject root = doc.object();
        const QJsonObject errObj = root.value(QStringLiteral("error")).toObject();
        const QString msg = errObj.value(QStringLiteral("message")).toString();
        const QString requestId = errObj.value(QStringLiteral("request_id")).toString();
        if (!msg.isEmpty()) {
            return requestId.isEmpty()
                ? msg
                : QStringLiteral("%1 (request_id: %2)").arg(msg, requestId);
        }
    }
    return reply->errorString();
}

void BackendClient::handleReplyError(
    const QString &context,
    QNetworkReply *reply,
    const QByteArray &body
) {
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    emit requestFailed(context, extractErrorMessage(body, reply), status);
}

void BackendClient::fetchHealth() {
    QNetworkReply *reply = m_network.get(makeRequest(buildApiUrl(QStringLiteral("/health"))));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray body = reply->readAll();
        if (reply->error() != QNetworkReply::NoError) {
            handleReplyError(QStringLiteral("health"), reply, body);
            reply->deleteLater();
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(body);
        if (!doc.isObject()) {
            emit requestFailed(
                QStringLiteral("health"),
                QStringLiteral("Invalid JSON received from /api/v1/health."),
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()
            );
            reply->deleteLater();
            return;
        }
        emit healthReceived(doc.object().toVariantMap());
        reply->deleteLater();
    });
}

void BackendClient::fetchProjects() {
    QNetworkReply *reply = m_network.get(makeRequest(buildApiUrl(QStringLiteral("/projects"))));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray body = reply->readAll();
        if (reply->error() != QNetworkReply::NoError) {
            handleReplyError(QStringLiteral("projects"), reply, body);
            reply->deleteLater();
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(body);
        if (!doc.isObject()) {
            emit requestFailed(
                QStringLiteral("projects"),
                QStringLiteral("Invalid JSON received from /api/v1/projects."),
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()
            );
            reply->deleteLater();
            return;
        }
        const QJsonObject root = doc.object();
        emit projectsReceived(
            root.value(QStringLiteral("items")).toArray().toVariantList(),
            root.value(QStringLiteral("total")).toInt()
        );
        reply->deleteLater();
    });
}

void BackendClient::createProject(const QJsonObject &payload) {
    const QByteArray encoded = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    QNetworkReply *reply = m_network.post(makeRequest(buildApiUrl(QStringLiteral("/projects"))), encoded);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray body = reply->readAll();
        if (reply->error() != QNetworkReply::NoError) {
            handleReplyError(QStringLiteral("createProject"), reply, body);
            reply->deleteLater();
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(body);
        if (!doc.isObject()) {
            emit requestFailed(
                QStringLiteral("createProject"),
                QStringLiteral("Invalid JSON received when creating project."),
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()
            );
            reply->deleteLater();
            return;
        }
        emit projectCreated(doc.object().toVariantMap());
        reply->deleteLater();
    });
}

void BackendClient::fetchAssets(const QString &projectId) {
    QUrl url = buildApiUrl(QStringLiteral("/assets"));
    if (!projectId.isEmpty()) {
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("project_id"), projectId);
        url.setQuery(query);
    }
    QNetworkReply *reply = m_network.get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray body = reply->readAll();
        if (reply->error() != QNetworkReply::NoError) {
            handleReplyError(QStringLiteral("assets"), reply, body);
            reply->deleteLater();
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(body);
        if (!doc.isObject()) {
            emit requestFailed(
                QStringLiteral("assets"),
                QStringLiteral("Invalid JSON received from /api/v1/assets."),
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()
            );
            reply->deleteLater();
            return;
        }
        const QJsonObject root = doc.object();
        emit assetsReceived(
            root.value(QStringLiteral("items")).toArray().toVariantList(),
            root.value(QStringLiteral("total")).toInt()
        );
        reply->deleteLater();
    });
}

void BackendClient::fetchJobs(const QString &projectId) {
    QUrl url = buildApiUrl(QStringLiteral("/jobs"));
    if (!projectId.isEmpty()) {
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("project_id"), projectId);
        url.setQuery(query);
    }
    QNetworkReply *reply = m_network.get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray body = reply->readAll();
        if (reply->error() != QNetworkReply::NoError) {
            handleReplyError(QStringLiteral("jobs"), reply, body);
            reply->deleteLater();
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(body);
        if (!doc.isObject()) {
            emit requestFailed(
                QStringLiteral("jobs"),
                QStringLiteral("Invalid JSON received from /api/v1/jobs."),
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()
            );
            reply->deleteLater();
            return;
        }
        const QJsonObject root = doc.object();
        emit jobsReceived(
            root.value(QStringLiteral("items")).toArray().toVariantList(),
            root.value(QStringLiteral("total")).toInt()
        );
        reply->deleteLater();
    });
}

void BackendClient::cancelJob(const QString &jobId) {
    const QUrl url = buildApiUrl(QStringLiteral("/jobs/%1/cancel").arg(jobId));
    QNetworkReply *reply = m_network.post(makeRequest(url), QByteArray("{}"));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray body = reply->readAll();
        if (reply->error() != QNetworkReply::NoError) {
            handleReplyError(QStringLiteral("cancelJob"), reply, body);
            reply->deleteLater();
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(body);
        if (!doc.isObject()) {
            emit requestFailed(
                QStringLiteral("cancelJob"),
                QStringLiteral("Invalid JSON received when cancelling job."),
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()
            );
            reply->deleteLater();
            return;
        }
        emit jobCancelled(doc.object().toVariantMap());
        reply->deleteLater();
    });
}

}  // namespace studioflow
