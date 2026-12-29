#include "app/AppConfig.h"
#include "app/ApplicationController.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QProcessEnvironment>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QTextStream>
#include <QVariant>

int main(int argc, char *argv[]) {
    QGuiApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("StudioFlow"));
    QCoreApplication::setOrganizationName(QStringLiteral("StudioFlow"));
    QCoreApplication::setApplicationVersion(QStringLiteral("0.1.0"));

    bool configOk = false;
    QString configError;
    const studioflow::AppConfig config = studioflow::AppConfig::resolve(
        QCoreApplication::arguments(),
        QProcessEnvironment::systemEnvironment(),
        &configOk,
        &configError
    );

    if (!configOk) {
        QTextStream(stderr) << "Configuration error: " << configError << Qt::endl;
        return 2;
    }

    if (config.checkConfigOnly) {
        QTextStream out(stdout);
        out << "StudioFlow " << QCoreApplication::applicationVersion() << Qt::endl;
        out << "backend_url=" << config.backendBaseUrl.toString() << Qt::endl;
        out << "request_timeout_ms=" << config.requestTimeoutMs << Qt::endl;
        out.flush();
        return 0;
    }

    // Use the Basic style so dark studio surface customization renders cleanly on Windows.
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    studioflow::ApplicationController controller(config);

    QQmlApplicationEngine engine;
    engine.setInitialProperties({
        {QStringLiteral("appController"), QVariant::fromValue(&controller)}
    });

    QObject::connect(
        &engine,
        &QQmlApplicationEngine::objectCreationFailed,
        &app,
        []() { QCoreApplication::exit(-1); },
        Qt::QueuedConnection
    );

    engine.loadFromModule(QStringLiteral("StudioFlow"), QStringLiteral("Main"));

    // Kick off initial backend connectivity and data load once the UI event loop starts.
    controller.refreshAll();

    return app.exec();
}
