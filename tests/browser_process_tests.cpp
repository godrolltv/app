#include <QtTest>
#include <QApplication>
#include <QElapsedTimer>
#include <QStandardPaths>
#include "browserprocess.h"
#include <QFontDatabase>

#ifdef Q_OS_WIN
#include <Windows.h>
#endif

class BrowserProcessTests : public QObject {
    Q_OBJECT
private slots:

    void cleanup() {
        qunsetenv("GODROLL_TEST_BROWSER_DELAY_MS");
        qunsetenv("GODROLL_TEST_BROWSER_FAIL_PREPARE");
    }

    void hideCancelsPendingOpenWithoutStartingOrShowingBrowser() {
        BrowserProcessController browser;
        browser.hideBrowser();
        QCOMPARE(browser.processId(), qint64(0));
        qputenv("GODROLL_TEST_BROWSER_DELAY_MS", "600");
        QJsonObject state;
        connect(&browser, &BrowserProcessController::stateReceived, this,
                [&](const QJsonObject &value) { state = value; });
        browser.toggleInventory();
        QVERIFY(browser.isPreparingForUser());
        browser.hideBrowser();
        QVERIFY(!browser.isPreparingForUser());
        QTRY_VERIFY_WITH_TIMEOUT(browser.isReady(), 15000);
        QTRY_VERIFY(state.contains("inventoryVisible"));
        QVERIFY(!state["inventoryVisible"].toBool());
        QVERIFY(!state["weaponsVisible"].toBool());
        browser.shutdown();
    }

    void inventoryHideShortcutNeverOpensOrRestoresBrowser() {
        BrowserProcessController browser;
        browser.hideVisibleInventory();
        QCOMPARE(browser.processId(), qint64(0));
        browser.toggleInventory();
        QTRY_VERIFY_WITH_TIMEOUT(browser.browserVisible() && browser.inventoryVisible(), 15000);
        browser.hideVisibleInventory();
        browser.hideVisibleInventory(); // repeat before the helper acknowledges the hide
        QTRY_VERIFY_WITH_TIMEOUT(!browser.browserVisible() && !browser.inventoryVisible(), 5000);
        QVERIFY(browser.isReady());
    }

    void preparationFailureClearsWaitingWithoutOpeningWindows() {
        qputenv("GODROLL_TEST_BROWSER_FAIL_PREPARE", "1");
        BrowserProcessController browser;
        QSignalSpy preparing(&browser, &BrowserProcessController::preparingChanged);
        QSignalSpy errors(&browser, &BrowserProcessController::errorOccurred);
        browser.toggleInventory();
        QVERIFY(browser.isPreparingForUser());
        QTRY_COMPARE_WITH_TIMEOUT(errors.count(), 1, 10000);
        QVERIFY(!browser.isPreparingForUser());
        QCOMPARE(preparing.count(), 2);
        QTRY_COMPARE_WITH_TIMEOUT(browser.processId(), qint64(0), 5000);
        QCOMPARE(errors.count(), 1);
    }


    void userRequestShowsPreparingStateAndReadyClearsItWithoutOpening() {
        qputenv("GODROLL_TEST_BROWSER_DELAY_MS", "600");
        BrowserProcessController browser;
        QSignalSpy preparing(&browser, &BrowserProcessController::preparingChanged);
        browser.warmUp();
        QVERIFY(!browser.isPreparingForUser());
        QCOMPARE(preparing.count(), 0);
        // Stop at ready, before queued commands are dispatched. No windows are opened.
        connect(&browser, &BrowserProcessController::preparingChanged, &browser, [&](bool active) {
            if (!active) browser.shutdown();
        });
        for (int i = 0; i < 10; ++i) browser.toggleInventory();
        QVERIFY(browser.isPreparingForUser());
        QCOMPARE(preparing.count(), 1);
        QCOMPARE(preparing[0][0].toBool(), true);
        QTRY_COMPARE_WITH_TIMEOUT(preparing.count(), 2, 15000);
        QCOMPARE(preparing[1][0].toBool(), false);
        QVERIFY(!browser.isPreparingForUser());
        QTRY_COMPARE_WITH_TIMEOUT(browser.processId(), qint64(0), 5000);
        qunsetenv("GODROLL_TEST_BROWSER_DELAY_MS");
    }

    void shutdownClearsPreparingStateBeforeChromiumIsReady() {
        qputenv("GODROLL_TEST_BROWSER_DELAY_MS", "2000");
        BrowserProcessController browser;
        QSignalSpy preparing(&browser, &BrowserProcessController::preparingChanged);
        browser.toggleInventory();
        QVERIFY(browser.isPreparingForUser());
        browser.shutdown();
        QVERIFY(!browser.isPreparingForUser());
        QCOMPARE(preparing.count(), 2);
        qunsetenv("GODROLL_TEST_BROWSER_DELAY_MS");
    }

    void warmUpDoesNotBlockLauncherOrShowWindows() {
        qputenv("GODROLL_TEST_BROWSER_DELAY_MS", "1800");
        BrowserProcessController browser;
        QSignalSpy ready(&browser, &BrowserProcessController::ready);
        QSignalSpy errors(&browser, &BrowserProcessController::errorOccurred);
        QSignalSpy preparing(&browser, &BrowserProcessController::preparingChanged);
        QJsonObject state;
        connect(&browser, &BrowserProcessController::stateReceived, this, [&](const QJsonObject &value) { state = value; });
        QElapsedTimer elapsed;
        elapsed.start();
        qint64 lastTick = 0, maxGap = 0;
        int ticks = 0;
        QTimer heartbeat;
        connect(&heartbeat, &QTimer::timeout, this, [&]() {
            const auto now = elapsed.elapsed(); maxGap = qMax(maxGap, now - lastTick); lastTick = now; ++ticks;
        });
        heartbeat.start(10);
        browser.warmUp();
        const auto callMs = elapsed.elapsed();
        QVERIFY2(callMs < 500, "Warm-up blocked the launcher thread");
        QTRY_VERIFY_WITH_TIMEOUT(ticks >= 10, 1000);
        QVERIFY(!browser.isReady());
        QTRY_VERIFY_WITH_TIMEOUT(browser.isReady(), 15000);
        QTRY_VERIFY(state.contains("weaponsUrl"));
        // Tabbed browsing warms only its shared window; separate windows stay uninitialized.
        QCOMPARE(state["weaponsUrl"].toString(), QString());
        QCOMPARE(state["inventoryUrl"].toString(), QString());
        QVERIFY(!state["weaponsVisible"].toBool());
        QVERIFY(!state["inventoryVisible"].toBool());
        QCOMPARE(ready.count(), 1);
        QCOMPARE(errors.count(), 0);
        QCOMPARE(preparing.count(), 0);
        const auto process = browser.processId();
        QVERIFY(process > 0);
        for (int i = 0; i < 20; ++i) browser.warmUp();
        QCOMPARE(browser.processId(), process);
        QVERIFY2(maxGap < 500, qPrintable(QString("Launcher event-loop pause: %1 ms").arg(maxGap)));
        qInfo() << "Async Chromium warm-up: call_ms=" << callMs << "max_launcher_gap_ms=" << maxGap << "ticks=" << ticks;
        browser.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(browser.processId(), qint64(0), 5000);
        QCOMPARE(errors.count(), 0);
        qunsetenv("GODROLL_TEST_BROWSER_DELAY_MS");
    }


};

int main(int argc, char **argv) {
    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
    QApplication app(argc, argv);
    QFontDatabase::addApplicationFont(":/qt/qml/GodrollLauncher/resources/fonts/SpaceGrotesk.ttf");
    app.setApplicationName("GodrollBrowserProcessTests");
    app.setOrganizationName("GodrollTests");
    app.setQuitOnLastWindowClosed(false);
    QStandardPaths::setTestModeEnabled(true);
    const auto args = app.arguments();
    if (args.size() == 4 && args[1] == "--browser-host") return runBrowserHost(app, args[2], args[3]);
    BrowserProcessTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "browser_process_tests.moc"
