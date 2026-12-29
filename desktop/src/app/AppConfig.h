#pragma once

#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <QUrl>

namespace studioflow {

struct AppConfig {
    QUrl backendBaseUrl = QUrl(QStringLiteral("http://127.0.0.1:8000"));
    int requestTimeoutMs = 10000;
    bool checkConfigOnly = false;

    static constexpr int kMinTimeoutMs = 500;
    static constexpr int kMaxTimeoutMs = 120000;

    static QUrl normalizeBaseUrl(const QUrl &rawUrl, QString *errorMessage = nullptr);

    static AppConfig resolve(
        const QStringList &arguments,
        const QProcessEnvironment &environment,
        bool *ok = nullptr,
        QString *errorMessage = nullptr
    );
};

}  // namespace studioflow
