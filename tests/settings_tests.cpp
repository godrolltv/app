#include <QtTest>
#include <QApplication>
#include <QUrlQuery>
#include "launchersettings.h"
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

    void godrollShortcutBuildsActionUrlAndPersistsOptOut() {
        // Catches Shift+Enter silently opening a normal weapon and an opt-out
        // being forgotten when the launcher restarts.
        WeaponSearchModel model;
        model.setShowLatestSeason(false);
        model.setWeapons(QJsonArray{QJsonObject{{"hash", "123456"}, {"name", "Test Weapon"}}});
        QUrl opened;
        model.setAppWindowOpener([&opened](const QUrl &url) { opened = url; return true; });
        model.openWeapon(0, false, true);
        QCOMPARE(opened.path(), QString("/123456/godroll"));
        QCOMPARE(QUrlQuery(opened).queryItemValue("source"), QString("app"));
        model.openWeapon(0, false);
        QCOMPARE(opened.path(), QString("/123456"));
        model.setShiftEnterGodroll(false);
        WeaponSearchModel restored;
        QVERIFY(!restored.shiftEnterGodroll());
        restored.setShowLatestSeason(false);
        restored.setWeapons(QJsonArray{QJsonObject{{"hash", "123456"}, {"name", "Test Weapon"}}});
        restored.setAppWindowOpener([&opened](const QUrl &url) { opened = url; return true; });
        restored.openWeapon(0, false, true);
        QCOMPARE(opened.path(), QString("/123456"));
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
