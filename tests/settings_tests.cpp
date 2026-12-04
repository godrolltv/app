#include <QtTest>
#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFontDatabase>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include "launchersettings.h"
#include "weaponsearchmodel.h"
#include "browserwindowpreferences.h"

class SettingsState : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool startupEnabled READ startupEnabled WRITE setStartupEnabled NOTIFY changed)
    Q_PROPERTY(bool autoRefresh READ autoRefresh WRITE setAutoRefresh NOTIFY changed)
    Q_PROPERTY(bool updateAvailable READ updateAvailable CONSTANT)
    Q_PROPERTY(QString latestVersion READ latestVersion CONSTANT)
public:
    bool updateAvailable() const { return false; }
    QString latestVersion() const { return QString(); }
    bool startupEnabled() const { return m_startup; }
    bool autoRefresh() const { return m_refresh; }
    void setStartupEnabled(bool value) { m_startup = value; emit changed(); }
    void setAutoRefresh(bool value) { m_refresh = value; emit changed(); }
signals:
    void changed();
private:
    bool m_startup = true;
    bool m_refresh = true;
};

class SettingsHotkey : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString shortcutText MEMBER shortcutText NOTIFY changed)
    Q_PROPERTY(bool registered MEMBER registered NOTIFY changed)
public:
    QString shortcutText = "Alt+G";
    bool registered = true;
    bool suspended = false;
    bool captureSuspended = false;
    bool settingsSuspended = false;
    Q_INVOKABLE void suspendForShortcutCapture() { captureSuspended = true; updateSuspension(); }
    Q_INVOKABLE void resumeAfterShortcutCapture() { captureSuspended = false; updateSuspension(); }
    Q_INVOKABLE void setSettingsFocusSuspended(bool value) { settingsSuspended = value; updateSuspension(); }
    void updateSuspension() { suspended = captureSuspended || settingsSuspended; }
    Q_INVOKABLE QVariantMap validateShortcutForUi(const QString &) {
        return {{"valid", true}, {"message", "Shortcut is available."}};
    }
    Q_INVOKABLE QString shortcutFromKey(int, int) { return "Ctrl+F9"; }
    Q_INVOKABLE bool setShortcut(const QString &value) { shortcutText = value; emit changed(); return true; }
signals:
    void changed();
};

class BrowserSink : public QObject {
    Q_OBJECT
public:
    QList<QUrl> urls;
public slots:
    void receive(const QUrl &url) { urls.append(url); }
};

class SettingsTests : public QObject {
    Q_OBJECT
private slots:
    void init() {
        qputenv("GODROLL_BROWSER_CUSTOM_WINDOW", "1");
        LauncherSettings settings;
        QCOMPARE(settings.format(), QSettings::IniFormat);
        QCOMPARE(settings.fileName(), isolatedLauncherSettingsPath());
        QVERIFY(!settings.fallbacksEnabled());
        settings.clear();
        settings.sync();
        QCOMPARE(settings.status(), QSettings::NoError);
    }

    void preferencesDefaultOnAndPersistIndependently() {
        WeaponSearchModel first;
        QVERIFY(first.inAppBrowser());
        QVERIFY(first.openInPWA());
        QVERIFY(!first.customWindowAvailable());
        QVERIFY(!first.customBrowserWindow());
        first.setCustomBrowserWindow(false);
        first.setInAppBrowser(false);
        first.setOpenInPWA(false);
        WeaponSearchModel second;
        QVERIFY(!second.inAppBrowser());
        QVERIFY(!second.openInPWA());
        QVERIFY(!second.customBrowserWindow());
        second.setInAppBrowser(true);
        WeaponSearchModel third;
        QVERIFY(third.inAppBrowser());
        QVERIFY(!third.openInPWA());
        QVERIFY(!third.customBrowserWindow());
        third.setCustomBrowserWindow(true);
        QVERIFY(!customBrowserWindowEnabled());
    }

    void internalWindowGateHidesSettingAndPreservesSavedPreference() {
        LauncherSettings settings;
        settings.setValue("customBrowserWindow", true);
        qputenv("GODROLL_BROWSER_CUSTOM_WINDOW", "0");
        WeaponSearchModel gated;
        QVERIFY(!gated.customWindowAvailable());
        QVERIFY(!gated.customBrowserWindow());
        QVERIFY(!customBrowserWindowEnabled());
        gated.setCustomBrowserWindow(true);
        QVERIFY(!gated.customBrowserWindow());
        QCOMPARE(settings.value("customBrowserWindow").toBool(), true);
        qunsetenv("GODROLL_BROWSER_CUSTOM_WINDOW");
        WeaponSearchModel defaultGate;
        QVERIFY(!defaultGate.customWindowAvailable());
        QVERIFY(!defaultGate.customBrowserWindow());
        qputenv("GODROLL_BROWSER_CUSTOM_WINDOW", "1");
        QVERIFY(!customBrowserWindowEnabled());
    }

    void existingPreferencesWithoutBrowserSettingDefaultToEnabled() {
        LauncherSettings settings;
        settings.setValue("openInPWA", false);
        settings.setValue("autoShowLatestSeason", false);
        settings.sync();
        QVERIFY(!settings.contains("inAppBrowser"));

        WeaponSearchModel model;
        QVERIFY(model.inAppBrowser());
        QVERIFY(!model.openInPWA());
        QVERIFY(!model.autoShowLatestSeason());
    }

    void browserRouting_data() {
        QTest::addColumn<bool>("embedded");
        QTest::addColumn<bool>("preferApp");
        QTest::addColumn<bool>("forceBrowser");
        QTest::addColumn<bool>("openerSucceeds");
        QTest::addColumn<QString>("expected");
        QTest::newRow("default") << true << true << false << true << "embedded";
        QTest::newRow("embedded-overrides-app-preference") << true << false << false << true << "embedded";
        QTest::newRow("chrome-app") << false << true << false << true << "external-app";
        QTest::newRow("browser-tab") << false << false << false << true << "browser";
        QTest::newRow("ctrl-bypasses-embedded") << true << true << true << true << "browser";
        QTest::newRow("ctrl-bypasses-app-mode") << false << true << true << true << "browser";
        QTest::newRow("embedded-fallback") << true << true << false << false << "browser";
        QTest::newRow("chrome-fallback") << false << true << false << false << "browser";
    }

    void browserRouting() {
        QFETCH(bool, embedded);
        QFETCH(bool, preferApp);
        QFETCH(bool, forceBrowser);
        QFETCH(bool, openerSucceeds);
        QFETCH(QString, expected);
        WeaponSearchModel model;
        model.setInAppBrowser(embedded);
        model.setOpenInPWA(preferApp);
        QString route;
        int embeddedRequests = 0;
        int appRequests = 0;
        model.setAppWindowOpener([&](const QUrl &) {
            ++embeddedRequests;
            if (openerSucceeds) route = "embedded";
            return openerSucceeds;
        });
        model.setBrowserAppOpener([&](const QUrl &) {
            ++appRequests;
            if (openerSucceeds) route = "external-app";
            return openerSucceeds;
        });
        BrowserSink sink;
        QDesktopServices::setUrlHandler("https", &sink, "receive");
        const QUrl url("https://godroll.tv/my-inventory?source=app");
        model.openPage(url, forceBrowser);
        QDesktopServices::unsetUrlHandler("https");
        if (!sink.urls.isEmpty()) {
            route = "browser";
            QCOMPARE(sink.urls, QList<QUrl>{url});
        }
        QCOMPARE(route, expected);
        QCOMPARE(embeddedRequests, !forceBrowser && embedded ? 1 : 0);
        QCOMPARE(appRequests, !forceBrowser && !embedded && preferApp ? 1 : 0);
    }

    void switchingBrowserModesDoesNotReuseTheOtherRoute_data() {
        QTest::addColumn<bool>("preferApp");
        QTest::newRow("regular-browser") << false;
        QTest::newRow("chrome-app") << true;
    }

    void switchingBrowserModesDoesNotReuseTheOtherRoute() {
        QFETCH(bool, preferApp);
        WeaponSearchModel model;
        QVERIFY(model.inAppBrowser()); // Fresh installs always default on.
        model.setOpenInPWA(preferApp);
        QStringList routes;
        model.setAppWindowOpener([&](const QUrl &) { routes.append("embedded"); return true; });
        model.setBrowserAppOpener([&](const QUrl &) { routes.append("chrome-app"); return true; });
        BrowserSink sink;
        QDesktopServices::setUrlHandler("https", &sink, "receive");
        const QList<QUrl> urls {
            QUrl("https://godroll.tv/my-inventory?source=app"),
            QUrl("https://godroll.tv/123?source=app")
        };
        for (bool embedded : {false, true, false}) {
            model.setInAppBrowser(embedded);
            for (const QUrl &url : urls) {
                const auto previousCount = sink.urls.size();
                model.openPage(url);
                if (sink.urls.size() > previousCount) routes.append("browser");
            }
        }
        QDesktopServices::unsetUrlHandler("https");
        const QString external = preferApp ? "chrome-app" : "browser";
        QCOMPARE(routes, QStringList({external, external, "embedded", "embedded", external, external}));
        // A previously saved off preference is not silently reset to default.
        WeaponSearchModel reloaded;
        QVERIFY(!reloaded.inAppBrowser());
    }

    void launcherTabsInteractionAndRendering_data() {
        QTest::addColumn<bool>("customWindowAvailable");
        QTest::newRow("internal-gate-off") << false;
        QTest::newRow("native-default") << false;
    }

    void launcherTabsInteractionAndRendering() {
        QFETCH(bool, customWindowAvailable);
        qputenv("GODROLL_BROWSER_CUSTOM_WINDOW", customWindowAvailable ? "1" : "0");
        WeaponSearchModel model;
        SettingsState state;
        SettingsHotkey launcher;
        SettingsHotkey inventory;
        inventory.shortcutText = "Shift+Tab";
        QQmlEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors) warnings.append(error.toString());
        });
        engine.rootContext()->setContextProperty("searchModel", &model);
        engine.rootContext()->setContextProperty("trayIcon", &state);
        engine.rootContext()->setContextProperty("manifestChecker", &state);
        engine.rootContext()->setContextProperty("hotkey", &launcher);
        engine.rootContext()->setContextProperty("appWindowHotkey", &inventory);
        engine.rootContext()->setContextProperty("updateChecker", &state);
        QQmlComponent component(&engine,
            QUrl::fromLocalFile(QString(TEST_SOURCE_DIR) + "/tests/settings_harness.qml"));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.get());
        QVERIFY(window);
        window->resize(700, 660);
        window->show();
        window->requestActivate();
        QTest::qWait(200);
        QTRY_VERIFY(window->isActive());
        QTRY_VERIFY(inventory.suspended);
        QVERIFY(!launcher.suspended);
        auto item = [&](const char *name) { return root->findChild<QQuickItem *>(name); };
        auto click = [&](QQuickItem *control) {
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                control->mapToScene(QPointF(control->width() / 2, control->height() / 2)).toPoint());
        };
        auto *embedded = item("inAppBrowserSwitch");
        auto *prefer = item("preferAppModeSwitch");
        auto *customWindow = item("customWindowSwitch");
        auto *inventoryButton = item("inventoryShortcutButton");
        auto *page = item("settingsDialog");
        auto *settingsTab = item("settingsTab");
        auto *shortcutsTab = item("shortcutsTab");
        auto *weaponsPage = item("weaponsPage");
        QVERIFY(embedded && prefer && customWindow && inventoryButton);
        QVERIFY(page && settingsTab && shortcutsTab && weaponsPage);
        QVERIFY(!weaponsPage->isEnabled());
        QVERIFY(!item("weaponsTab"));
        QVERIFY(!inventoryButton->isVisible());
        QVERIFY(embedded->property("checked").toBool());
        QVERIFY(!prefer->isEnabled());
        QVERIFY(!prefer->isVisible());
        QCOMPARE(customWindow->isVisible(), customWindowAvailable);
        QCOMPARE(customWindow->property("checked").toBool(), customWindowAvailable);
        if (customWindowAvailable) {
            click(customWindow);
            QVERIFY(!model.customBrowserWindow());
            click(customWindow);
            QVERIFY(model.customBrowserWindow());
        }
        QCOMPARE(inventoryButton->property("text").toString(), QString("Change My Inventory shortcut"));
        const QString output = QString(TEST_SOURCE_DIR) + "/build-clean/tabs-review";
        QVERIFY(QDir().mkpath(output));
        QVERIFY(window->grabWindow().save(output + "/default.png"));
        click(embedded);
        QVERIFY(!model.inAppBrowser());
        QVERIFY(!customWindow->isEnabled());
        QVERIFY(!customWindow->isVisible());
        QVERIFY(prefer->isEnabled());
        QVERIFY(prefer->isVisible());
        QCOMPARE(model.customBrowserWindow(), customWindowAvailable);
        click(prefer);
        QVERIFY(!model.openInPWA());
        click(embedded);
        QVERIFY(model.inAppBrowser());
        QVERIFY(!prefer->isEnabled());
        QVERIFY(!prefer->isVisible());
        QCOMPARE(customWindow->isVisible(), customWindowAvailable);
        QVERIFY(!prefer->property("checked").toBool());
        click(embedded);
        QTest::qWait(150);
        QVERIFY(window->grabWindow().save(output + "/external.png"));
        click(shortcutsTab);
        QTRY_VERIFY(inventoryButton->isVisible());
        QVERIFY(!embedded->isVisible());
        QVERIFY(!customWindow->isVisible());
        QVERIFY(!prefer->isVisible());
        QCOMPARE(page->property("currentTab").toInt(), 1);
        inventory.shortcutText.clear();
        inventory.registered = false;
        emit inventory.changed();
        QCOMPARE(inventoryButton->property("description").toString(), QString("Not assigned · Open My Inventory"));
        QVERIFY(!inventoryButton->property("unavailable").toBool());
        inventory.shortcutText = "Shift+Tab";
        inventory.registered = true;
        emit inventory.changed();
        QTest::qWait(150);
        QVERIFY(window->grabWindow().save(output + "/shortcuts.png"));
        inventory.registered = false;
        emit inventory.changed();
        QVERIFY(inventoryButton->property("description").toString().contains("Unavailable"));
        click(inventoryButton);
        auto *dialog = item("settingsShortcutDialog");
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->isVisible());
        QVERIFY(launcher.suspended && inventory.suspended);
        QTest::qWait(200);
        QVERIFY(window->grabWindow().save(output + "/shortcut.png"));
        QQuickWindow otherWindow;
        otherWindow.show();
        otherWindow.requestActivate();
        QTRY_VERIFY(!window->isActive());
        QVERIFY(launcher.suspended && inventory.suspended);
        window->requestActivate();
        QTRY_VERIFY(window->isActive());
        QVERIFY(QMetaObject::invokeMethod(dialog, "closeDialog"));
        QTRY_VERIFY(!dialog->isVisible());
        QVERIFY(!launcher.suspended);
        QVERIFY(inventory.suspended);
        QTRY_VERIFY(inventoryButton->hasActiveFocus());
        otherWindow.requestActivate();
        QTRY_VERIFY(!window->isActive());
        QTRY_VERIFY(!inventory.suspended);
        window->requestActivate();
        QTRY_VERIFY(window->isActive());
        QTRY_VERIFY(inventory.suspended);
        inventoryButton->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Tab, Qt::ShiftModifier);
        QTRY_VERIFY(item("globalShortcutButton")->hasActiveFocus());
        // The launcher's other shortcut editor may own capture while Settings
        // is still open. Settings focus changes must not release that owner.
        otherWindow.requestActivate();
        QTRY_VERIFY(!window->isActive());
        inventory.suspendForShortcutCapture();
        window->requestActivate();
        QTRY_VERIFY(window->isActive());
        otherWindow.requestActivate();
        QTRY_VERIFY(!window->isActive());
        QVERIFY(inventory.suspended);
        QVERIFY(inventory.captureSuspended);
        inventory.resumeAfterShortcutCapture();
        QVERIFY(!inventory.suspended);
        window->requestActivate();
        QTRY_VERIFY(window->isActive());
        click(inventoryButton);
        QTRY_VERIFY(dialog->isVisible());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->isVisible());
        QCOMPARE(page->property("currentTab").toInt(), 1);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!page->isVisible());
        QVERIFY(weaponsPage->isEnabled());
        QTRY_VERIFY(!inventory.suspended);
        window->hide();
        QTRY_VERIFY(!window->isVisible());
        QVERIFY(!launcher.suspended && !inventory.suspended);
        otherWindow.close();
        window->show();
        window->requestActivate();
        window->setWidth(700);
        window->setHeight(660);
        QVERIFY(QMetaObject::invokeMethod(page, "openDialog"));
        QTest::qWait(200);
        click(settingsTab);
        QTest::qWait(150);
        auto *scroll = item("settingsScroll");
        QVERIFY(scroll);
        auto *flickable = qvariant_cast<QQuickItem *>(scroll->property("contentItem"));
        QVERIFY(flickable);
        flickable->setProperty("contentY", flickable->property("contentHeight").toReal() - flickable->height());
        QTest::qWait(100);
        click(item("startupSwitch"));
        QVERIFY(!state.startupEnabled());
        click(item("autoRefreshSwitch"));
        QVERIFY(!state.autoRefresh());
        QTest::qWait(150);
        QVERIFY(window->grabWindow().save(output + "/general.png"));
        // Arrow-key tab navigation follows the visual tab order.
        settingsTab->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Right);
        QTRY_COMPARE(page->property("currentTab").toInt(), 1);
        QTest::keyClick(window, Qt::Key_Left);
        QTRY_COMPARE(page->property("currentTab").toInt(), 0);
        click(item("closeSettingsButton"));
        QTRY_VERIFY(!page->isVisible());
        QVERIFY(!inventory.suspended);
        QVERIFY(weaponsPage->isEnabled());
        QVERIFY(!item("globalShortcutButton")->property("description").toString().contains(QChar(0x2014)));
        QVERIFY(!inventoryButton->property("description").toString().contains(QChar(0x2014)));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }
};

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    QFontDatabase::addApplicationFont(":/qt/qml/GodrollLauncher/resources/fonts/SpaceGrotesk.ttf");
    SettingsTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "settings_tests.moc"
