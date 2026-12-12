#include <QtTest>
#include <QApplication>
#include <QUrlQuery>
#include "launchersettings.h"
#include "destinymonitor.h"
#include "weaponsearchmodel.h"
#include "browserwindowpreferences.h"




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



    void shortcutModeSurvivesUpgradeAndRestart() {
        LauncherSettings settings;
        QCOMPARE(DestinyMonitor().mode(), 0);
        settings.setValue("shortcutsOnlyWhileDestinyRuns", true);
        settings.setValue("allowLauncherShortcutOutsideGame", true);
        DestinyMonitor upgraded;
        QCOMPARE(upgraded.mode(), 1);
        upgraded.setMode(DestinyMonitor::GameFocused);
        DestinyMonitor restored;
        QVERIFY(restored.focusedMode());
        QVERIFY(restored.allowLauncherShortcut());
        restored.setMode(DestinyMonitor::Always);
        DestinyMonitor unrestricted;
        QCOMPARE(unrestricted.mode(), 0);
        QVERIFY(!unrestricted.shortcutsPaused());
    }

#ifdef Q_OS_WIN
    void focusChangesReleaseShortcutsAndFollowBrowserRestarts() {
        quint32 foreground = 0;
        qint64 browser = 0;
        DestinyMonitor monitor([&] { return browser; }, [&] { return foreground; });
        monitor.setMode(DestinyMonitor::GameFocused);
        QVERIFY(monitor.registrationPaused());
        foreground = quint32(QCoreApplication::applicationPid());
        QTRY_VERIFY(!monitor.registrationPaused());
        foreground = 0xfffffffeu;
        QVERIFY(monitor.shortcutsPaused()); // Don't act on a queued key after Alt+Tab.
        QTRY_VERIFY(monitor.registrationPaused());
        browser = foreground;
        QTRY_VERIFY(!monitor.registrationPaused());
        browser = 0xfffffffdu;
        QTRY_VERIFY(monitor.registrationPaused());
        foreground = quint32(browser);
        QTRY_VERIFY(!monitor.registrationPaused());
        foreground = 0;
        QTRY_VERIFY(monitor.registrationPaused());
    }
#endif

    void preferencesDefaultOnAndPersistIndependently() {
        WeaponSearchModel first;
        QVERIFY(first.inAppBrowser());
        QVERIFY(first.openInPWA());
        QVERIFY(first.customWindowAvailable());
        QVERIFY(first.customBrowserWindow());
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
        QVERIFY(customBrowserWindowEnabled());
    }


    void browserAppearancePersistsAndClamps() {
        WeaponSearchModel first;
        QVERIFY(!first.hideBrowserHeader());
        first.setHideBrowserHeader(true);
        QCOMPARE(first.windowMargin(), 16);
        QCOMPARE(first.windowOpacity(), 100);
        first.setWindowMargin(32);
        first.setWindowOpacity(75.1);
        WeaponSearchModel second;
        QVERIFY(second.hideBrowserHeader());
        QCOMPARE(second.windowMargin(), 32);
        QCOMPARE(second.windowOpacity(), 75.1);
        second.setWindowMargin(999);
        second.setWindowOpacity(-1);
        QCOMPARE(second.windowMargin(), 999);
        QCOMPARE(second.horizontalWindowMargin(), 999);
        QCOMPARE(second.verticalWindowMargin(), 999);
        second.setBrowserMarginsLocked(false);
        second.setHorizontalWindowMargin(10000);
        second.setVerticalWindowMargin(20000);
        WeaponSearchModel third;
        QCOMPARE(third.horizontalWindowMargin(), 10000);
        QCOMPARE(third.verticalWindowMargin(), 20000);
        QCOMPARE(second.windowOpacity(), 30);
        second.setWindowMargin(-1);
        second.setWindowOpacity(999);
        QCOMPARE(second.windowMargin(), 0);
        QCOMPARE(second.windowOpacity(), 100);
    }

    void automaticGodrollDefaultsOffAndPreservesManualOverride() {
        // Catches upgrades opting users in, lost saved preferences, and Shift
        // failing to load Godroll when automatic loading is disabled.
        LauncherSettings settings;
        settings.setValue("shiftEnterGodroll", true);
        settings.sync();
        WeaponSearchModel model;
        QVERIFY(!model.automaticallyLoadGodroll());
        model.setShowLatestSeason(false);
        model.setWeapons(QJsonArray{QJsonObject{{"hash", "123456"}, {"name", "Test Weapon"}}});
        QUrl opened;
        model.setAppWindowOpener([&opened](const QUrl &url) { opened = url; return true; });
        model.openWeapon(0, false, true);
        QCOMPARE(opened.path(), QString("/123456/godroll"));
        QCOMPARE(QUrlQuery(opened).queryItemValue("source"), QString("app"));
        model.openWeapon(0, false);
        QCOMPARE(opened.path(), QString("/123456"));
        model.setAutomaticallyLoadGodroll(true);
        model.openWeapon(0, false);
        QCOMPARE(opened.path(), QString("/123456/godroll"));
        model.openWeapon(0, false, true);
        QCOMPARE(opened.path(), QString("/123456/godroll"));
        WeaponSearchModel restored;
        QVERIFY(restored.automaticallyLoadGodroll());
        restored.setShowLatestSeason(false);
        restored.setWeapons(QJsonArray{QJsonObject{{"hash", "123456"}, {"name", "Test Weapon"}}});
        restored.setAppWindowOpener([&opened](const QUrl &url) { opened = url; return true; });
        restored.openWeapon(0, false);
        QCOMPARE(opened.path(), QString("/123456/godroll"));
        restored.setAutomaticallyLoadGodroll(false);
        WeaponSearchModel disabled;
        QVERIFY(!disabled.automaticallyLoadGodroll());
        restored.openWeapon(0, false);
        QCOMPARE(opened.path(), QString("/123456"));
        restored.openWeapon(0, false, true);
        QCOMPARE(opened.path(), QString("/123456/godroll"));
    }

    void browserMarginLockPersistsAndLinksBothDirections() {
        WeaponSearchModel model;
        QVERIFY(model.browserMarginsLocked());
        model.setHorizontalWindowMargin(120);
        QCOMPARE(model.verticalWindowMargin(), 120);
        model.setVerticalWindowMargin(200);
        QCOMPARE(model.horizontalWindowMargin(), 200);
        model.setBrowserMarginsLocked(false);
        model.setVerticalWindowMargin(80);
        QCOMPARE(model.horizontalWindowMargin(), 200);
        WeaponSearchModel restored;
        QVERIFY(!restored.browserMarginsLocked());
        restored.setBrowserMarginsLocked(true);
        QCOMPARE(restored.verticalWindowMargin(), 200);
        WeaponSearchModel linked;
        QVERIFY(linked.browserMarginsLocked());
    }








};

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    SettingsTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "settings_tests.moc"
