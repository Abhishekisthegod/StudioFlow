#include "app/AppConfig.h"

#include <QCommandLineOption>
#include <QCommandLineParser>

namespace studioflow {

QUrl AppConfig::normalizeBaseUrl(const QUrl &rawUrl, QString *errorMessage) {
    if (!rawUrl.isValid() || rawUrl.host().isEmpty()) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("Backend URL must be a valid http:// or https:// URL.");
        }
        return {};
    }

    const QString scheme = rawUrl.scheme().toLower();
    if (scheme != QStringLiteral("http") && scheme != QStringLiteral("https")) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("Backend URL scheme must be http or https.");
        }
        return {};
    }

    QUrl normalized = rawUrl;
    QString path = normalized.path();
    while (path.endsWith(QLatin1Char('/'))) {
        path.chop(1);
    }
    normalized.setPath(path);
    normalized.setQuery(QString());
    normalized.setFragment(QString());
    return normalized;
}

AppConfig AppConfig::resolve(
    const QStringList &arguments,
    const QProcessEnvironment &environment,
    bool *ok,
    QString *errorMessage
) {
    AppConfig config;
    if (ok != nullptr) {
        *ok = true;
    }

    const auto setFailure = [ok, errorMessage](const QString &msg) {
        if (ok != nullptr) {
            *ok = false;
        }
        if (errorMessage != nullptr) {
            *errorMessage = msg;
        }
    };

    // Environment defaults.
    if (environment.contains(QStringLiteral("STUDIOFLOW_BACKEND_URL"))) {
        const QString envUrl = environment.value(QStringLiteral("STUDIOFLOW_BACKEND_URL")).trimmed();
        if (!envUrl.isEmpty()) {
            QString urlError;
            const QUrl normalized = normalizeBaseUrl(QUrl(envUrl), &urlError);
            if (!normalized.isValid()) {
                setFailure(QStringLiteral("Invalid STUDIOFLOW_BACKEND_URL: %1").arg(urlError));
                return config;
            }
            config.backendBaseUrl = normalized;
        }
    }

    if (environment.contains(QStringLiteral("STUDIOFLOW_REQUEST_TIMEOUT_MS"))) {
        const QString envTimeout =
            environment.value(QStringLiteral("STUDIOFLOW_REQUEST_TIMEOUT_MS")).trimmed();
        bool parsedOk = false;
        const int parsed = envTimeout.toInt(&parsedOk);
        if (!parsedOk || parsed < kMinTimeoutMs || parsed > kMaxTimeoutMs) {
            setFailure(
                QStringLiteral("STUDIOFLOW_REQUEST_TIMEOUT_MS must be an integer between %1 and %2.")
                    .arg(kMinTimeoutMs)
                    .arg(kMaxTimeoutMs)
            );
            return config;
        }
        config.requestTimeoutMs = parsed;
    }

    // CLI overrides.
    QCommandLineParser parser;
    parser.setSingleDashWordOptionMode(QCommandLineParser::ParseAsLongOptions);

    const QCommandLineOption backendUrlOption(
        QStringLiteral("backend-url"),
        QStringLiteral("StudioFlow FastAPI backend base URL."),
        QStringLiteral("url")
    );
    const QCommandLineOption timeoutOption(
        QStringLiteral("timeout-ms"),
        QStringLiteral("HTTP request timeout in milliseconds."),
        QStringLiteral("ms")
    );
    const QCommandLineOption checkConfigOption(
        QStringLiteral("check-config"),
        QStringLiteral("Print resolved configuration and exit without launching the UI.")
    );

    parser.addOption(backendUrlOption);
    parser.addOption(timeoutOption);
    parser.addOption(checkConfigOption);

    if (!parser.parse(arguments)) {
        setFailure(parser.errorText());
        return config;
    }

    if (parser.isSet(backendUrlOption)) {
        QString urlError;
        const QUrl normalized = normalizeBaseUrl(QUrl(parser.value(backendUrlOption).trimmed()), &urlError);
        if (!normalized.isValid()) {
            setFailure(QStringLiteral("Invalid --backend-url: %1").arg(urlError));
            return config;
        }
        config.backendBaseUrl = normalized;
    }

    if (parser.isSet(timeoutOption)) {
        bool parsedOk = false;
        const int parsed = parser.value(timeoutOption).trimmed().toInt(&parsedOk);
        if (!parsedOk || parsed < kMinTimeoutMs || parsed > kMaxTimeoutMs) {
            setFailure(
                QStringLiteral("--timeout-ms must be an integer between %1 and %2.")
                    .arg(kMinTimeoutMs)
                    .arg(kMaxTimeoutMs)
            );
            return config;
        }
        config.requestTimeoutMs = parsed;
    }

    config.checkConfigOnly = parser.isSet(checkConfigOption);
    return config;
}

}  // namespace studioflow
