#include "app/AppConfig.h"

#include <QProcessEnvironment>
#include <QStringList>
#include <QtTest/QtTest>

using studioflow::AppConfig;

class TestAppConfig : public QObject {
    Q_OBJECT

private slots:
    void defaults() {
        bool ok = false;
        QString err;
        const AppConfig cfg = AppConfig::resolve(
            {QStringLiteral("studioflow")},
            QProcessEnvironment(),
            &ok,
            &err
        );
        QVERIFY2(ok, qPrintable(err));
        QCOMPARE(cfg.backendBaseUrl.toString(), QStringLiteral("http://127.0.0.1:8000"));
        QCOMPARE(cfg.requestTimeoutMs, 10000);
        QVERIFY(!cfg.checkConfigOnly);
    }

    void environmentAndCliPrecedence() {
        QProcessEnvironment env;
        env.insert(QStringLiteral("STUDIOFLOW_BACKEND_URL"), QStringLiteral("http://env-host:8001/"));
        env.insert(QStringLiteral("STUDIOFLOW_REQUEST_TIMEOUT_MS"), QStringLiteral("5000"));

        bool ok = false;
        QString err;
        const AppConfig cfg = AppConfig::resolve(
            {
                QStringLiteral("studioflow"),
                QStringLiteral("--backend-url"),
                QStringLiteral("https://studio.internal:9443///"),
                QStringLiteral("--timeout-ms"),
                QStringLiteral("15000"),
                QStringLiteral("--check-config")
            },
            env,
            &ok,
            &err
        );
        QVERIFY2(ok, qPrintable(err));
        QCOMPARE(cfg.backendBaseUrl.toString(), QStringLiteral("https://studio.internal:9443"));
        QCOMPARE(cfg.requestTimeoutMs, 15000);
        QVERIFY(cfg.checkConfigOnly);
    }

    void rejectsInvalidUrlScheme() {
        bool ok = true;
        QString err;
        AppConfig::resolve(
            {
                QStringLiteral("studioflow"),
                QStringLiteral("--backend-url"),
                QStringLiteral("ftp://example.com")
            },
            QProcessEnvironment(),
            &ok,
            &err
        );
        QVERIFY(!ok);
        QVERIFY(!err.isEmpty());
    }

    void rejectsOutOfRangeTimeout() {
        bool ok = true;
        QString err;
        AppConfig::resolve(
            {
                QStringLiteral("studioflow"),
                QStringLiteral("--timeout-ms"),
                QStringLiteral("50")
            },
            QProcessEnvironment(),
            &ok,
            &err
        );
        QVERIFY(!ok);
        QVERIFY(!err.isEmpty());
    }
};

QTEST_MAIN(TestAppConfig)
#include "test_app_config.moc"
