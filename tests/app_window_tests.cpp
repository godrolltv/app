#include <QtTest>
#include "appwindowcontroller.h"
#include "globalhotkey.h"
#include "launchersettings.h"

#ifdef Q_OS_WIN
class NativeHotkeyProbe : public GlobalHotkey {
public:
    NativeHotkeyProbe() : GlobalHotkey("testQueuedShortcut", "Ctrl+Alt+Shift+F24", false) {}

    bool press() {
        MSG message = {};
        message.message = WM_HOTKEY;
        qintptr result = 0;
        // Discover this instance's ID through its native filter, without
        // sending keyboard input to any application or exposing private state.
        for (int id = 1; id < 1024; ++id) {
            message.wParam = id;
            if (nativeEventFilter("windows_generic_MSG", &message, &result))
                return true;
        }
        return false;
    }
};
#endif

class FakeWindowBackend : public AppWindowBackend {
public:
    QUrl current;
    QUrl requested;
    bool loading = false;
    bool exists = false;
    bool visible = false;
    bool foreground = false;
    bool available = true;
    int windowsCreated = 0;
    int navigations = 0;
    int foregroundRequests = 0;
    int closeRequests = 0;
    mutable int visibilityQueries = 0;
    mutable int foregroundQueries = 0;

    bool ensureWindow() override {
        if (!available) return false;
        if (!exists) { exists = true; ++windowsCreated; }
        return true;
    }
    QUrl currentUrl() const override { return current; }
    QUrl requestedUrl() const override { return requested; }
    bool isLoading() const override { return loading; }
    bool isVisible() const override { ++visibilityQueries; return visible; }
    bool isForeground() const override { ++foregroundQueries; return visible && foreground; }
    void closeWindow() override { visible = false; foreground = false; ++closeRequests; }
    void navigate(const QUrl &url) override { ++navigations; requested = url; loading = true; }
    void showMaximizedAndActivate() override { visible = true; foreground = true; ++foregroundRequests; }
};

class AppWindowTests : public QObject {
    Q_OBJECT
private slots:
    void optionalInventoryShortcutStartsUnassignedAndPreservesSavedChoice() {
#ifdef Q_OS_WIN
        const QString key("testOptionalInventoryShortcut");
        LauncherSettings settings;
        settings.remove(key);
        {
            GlobalHotkey shortcut(key, QString(), true);
            QVERIFY(shortcut.shortcutText().isEmpty());
            QVERIFY(!shortcut.isRegistered());
            QVERIFY(shortcut.lastErrorMessage().isEmpty());
            QVERIFY(!settings.contains(key));
            QSignalSpy failures(&shortcut, &GlobalHotkey::registrationFailed);
            shortcut.suspendForShortcutCapture();
            shortcut.resumeAfterShortcutCapture();
            shortcut.setSettingsFocusSuspended(true);
            shortcut.setSettingsFocusSuspended(false);
            QCOMPARE(failures.count(), 0);
            QVERIFY(!shortcut.isRegistered());
        }
        settings.setValue(key, "Ctrl+Alt+Shift+F23");
        {
            GlobalHotkey shortcut(key, QString(), true);
            QCOMPARE(shortcut.shortcutText(), QKeySequence("Ctrl+Alt+Shift+F23").toString(QKeySequence::NativeText));
            QCOMPARE(settings.value(key).toString(), QString("Ctrl+Alt+Shift+F23"));
        }
        settings.setValue(key, "");
        {
            GlobalHotkey shortcut(key, QString(), true);
            QVERIFY(shortcut.shortcutText().isEmpty());
            QVERIFY(!shortcut.isRegistered());
            QVERIFY(shortcut.lastErrorMessage().isEmpty());
        }
        settings.remove(key);
#endif
    }

    void nativeShortcutIsQueuedAndCannotReenterDuringBrowserStartup() {
#ifdef Q_OS_WIN
        NativeHotkeyProbe shortcut;
        QVERIFY(shortcut.isRegistered());
        QSignalSpy activated(&shortcut, &GlobalHotkey::activated);
        connect(&shortcut, &GlobalHotkey::activated, &shortcut, [&]() {
            // Simulate Chromium initialization pumping Windows/Qt events.
            QVERIFY(shortcut.press());
            QCoreApplication::processEvents();
        });
        for (int i = 0; i < 20; ++i)
            QVERIFY(shortcut.press());
        QCOMPARE(activated.count(), 0); // Never inside the native callback.
        QTRY_COMPARE(activated.count(), 1);
        QCoreApplication::processEvents();
        QCOMPARE(activated.count(), 1);
        QVERIFY(shortcut.press());
        QTRY_COMPARE(activated.count(), 2); // Later deliberate toggles still work.
#endif
    }

    void queuedShortcutRespectsSuspensionAndObjectLifetime() {
#ifdef Q_OS_WIN
        auto shortcut = std::make_unique<NativeHotkeyProbe>();
        QVERIFY(shortcut->isRegistered());
        int activations = 0;
        connect(shortcut.get(), &GlobalHotkey::activated, this, [&]() { ++activations; });
        QVERIFY(shortcut->press());
        shortcut->setSettingsFocusSuspended(true);
        QCoreApplication::processEvents();
        QCOMPARE(activations, 0);
        shortcut->setSettingsFocusSuspended(false);
        QVERIFY(shortcut->press());
        QTRY_COMPARE(activations, 1);
        QVERIFY(shortcut->press());
        shortcut.reset();
        QCoreApplication::processEvents();
        QCOMPARE(activations, 1);
#endif
    }

    void externalInventoryShortcutNeverControlsExistingInAppWindow() {
        auto backend = std::make_unique<FakeWindowBackend>();
        auto *fake = backend.get();
        AppWindowController controller(std::move(backend));
        QList<QUrl> externalRequests;
        auto external = [&](const QUrl &url) { externalRequests.append(url); };

        controller.handleInventoryShortcut(false, external);
        QCOMPARE(fake->windowsCreated, 0);
        QCOMPARE(fake->visibilityQueries, 0);
        QCOMPARE(fake->foregroundQueries, 0);

        controller.handleInventoryShortcut(true, external);
        QCOMPARE(fake->windowsCreated, 1);
        QCOMPARE(fake->navigations, 1);
        QCOMPARE(fake->foregroundRequests, 1);

        const int visibilityQueries = fake->visibilityQueries;
        const int foregroundQueries = fake->foregroundQueries;
        // Switching off must not toggle an already foregrounded window.
        controller.handleInventoryShortcut(false, external);
        QVERIFY(fake->visible);
        QCOMPARE(fake->closeRequests, 0);
        // Nor should it bring a background in-app window forward.
        fake->foreground = false;
        controller.handleInventoryShortcut(false, external);
        QVERIFY(!fake->foreground);
        QCOMPARE(fake->foregroundRequests, 1);
        QCOMPARE(fake->visibilityQueries, visibilityQueries);
        QCOMPARE(fake->foregroundQueries, foregroundQueries);
        QCOMPARE(fake->navigations, 1);
        QCOMPARE(externalRequests, QList<QUrl>({
            QUrl("https://godroll.tv/my-inventory?source=app"),
            QUrl("https://godroll.tv/my-inventory?source=app"),
            QUrl("https://godroll.tv/my-inventory?source=app")
        }));

        controller.handleInventoryShortcut(true, external);
        QCOMPARE(fake->windowsCreated, 1);
        QCOMPARE(fake->foregroundRequests, 2);
        controller.handleInventoryShortcut(true, external);
        QCOMPARE(fake->closeRequests, 1);
    }

    void settingsAndEditorSuspensionsHaveIndependentOwnership() {
#ifdef Q_OS_WIN
        GlobalHotkey shortcut("testSettingsOwnership", "Ctrl+Alt+Shift+F21", true);
        if (!shortcut.isRegistered())
            QSKIP("Dedicated test shortcut is already in use.");
        auto available = []() {
            constexpr int probeId = 0x4753;
            const bool free = RegisterHotKey(nullptr, probeId,
                MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_NOREPEAT, VK_F21);
            if (free) UnregisterHotKey(nullptr, probeId);
            return free;
        };
        QVERIFY(!available());
        shortcut.setSettingsFocusSuspended(true);
        QVERIFY(available());
        shortcut.suspendForShortcutCapture();
        shortcut.setSettingsFocusSuspended(false);
        QVERIFY(available());
        shortcut.setSettingsFocusSuspended(true);
        shortcut.resumeAfterShortcutCapture();
        QVERIFY(available());
        shortcut.setSettingsFocusSuspended(false);
        QVERIFY(!available());
        // Capture belonging to the launcher's editor, not the Settings editor.
        shortcut.suspendForShortcutCapture();
        shortcut.setSettingsFocusSuspended(true);
        shortcut.setSettingsFocusSuspended(false);
        QVERIFY(available());
        shortcut.resumeAfterShortcutCapture();
        QVERIFY(!available());
#endif
    }

    void backgroundWindowIsRaisedBeforeItCanBeClosed_data() {
        QTest::addColumn<bool>("loading");
        QTest::newRow("loaded") << false;
        QTest::newRow("loading") << true;
    }

    void backgroundWindowIsRaisedBeforeItCanBeClosed() {
        QFETCH(bool, loading);
        auto backend = std::make_unique<FakeWindowBackend>();
        auto *fake = backend.get();
        AppWindowController controller(std::move(backend));
        controller.toggle();
        fake->loading = loading;
        fake->current = QUrl("https://godroll.tv/123?source=app");
        fake->foreground = false;
        controller.toggle();
        QVERIFY(fake->visible);
        QVERIFY(fake->foreground);
        QCOMPARE(fake->windowsCreated, 1);
        QCOMPARE(fake->navigations, 1);
        QCOMPARE(fake->foregroundRequests, 2);
        QCOMPARE(fake->closeRequests, 0);
        QCOMPARE(fake->current.path(), QString("/123"));
        controller.toggle();
        QVERIFY(!fake->visible);
        QCOMPARE(fake->closeRequests, 1);
    }

    void shortcutTogglesDuringLoadingWithoutCreatingOrReloadingWindow() {
        auto backend = std::make_unique<FakeWindowBackend>();
        auto *fake = backend.get();
        AppWindowController controller(std::move(backend));
        controller.toggle();
        QVERIFY(fake->visible);
        controller.toggle();
        QVERIFY(!fake->visible);
        QCOMPARE(fake->navigations, 1);
        controller.toggle();
        QVERIFY(fake->visible);
        QCOMPARE(fake->windowsCreated, 1);
        QCOMPARE(fake->navigations, 1);
        QCOMPARE(fake->foregroundRequests, 2);
        QCOMPARE(fake->closeRequests, 1);
    }

    void closedWeaponReopensWithoutNavigatingToInventory() {
        auto backend = std::make_unique<FakeWindowBackend>();
        auto *fake = backend.get();
        AppWindowController controller(std::move(backend));
        QVERIFY(controller.openAppWindow(QUrl("https://godroll.tv/123?source=app")));
        fake->closeWindow();
        QVERIFY(!fake->visible);
        QCOMPARE(fake->navigations, 1);
        QVERIFY(controller.openAppWindow(QUrl("https://godroll.tv/123?source=app")));
        QCOMPARE(fake->requested.path(), QString("/123"));
        QCOMPARE(fake->navigations, 1);
        QCOMPARE(fake->windowsCreated, 1);
    }

    void hashOnlyWeaponRequestPreservesGeneratedSlugAndRoll() {
        auto backend = std::make_unique<FakeWindowBackend>();
        auto *fake = backend.get();
        AppWindowController controller(std::move(backend));
        fake->current = QUrl("https://godroll.tv/123/red-tape/roll?source=app");
        fake->loading = false;
        QVERIFY(controller.openAppWindow(QUrl("https://godroll.tv/123?source=app")));
        QCOMPARE(fake->navigations, 0);
        QVERIFY(controller.openAppWindow(QUrl("https://godroll.tv/1234?source=app")));
        QCOMPARE(fake->navigations, 1);
        QCOMPARE(fake->requested.path(), QString("/1234"));
    }

    void firstUseOpensInventory() {
        auto backend = std::make_unique<FakeWindowBackend>();
        auto *fake = backend.get();
        AppWindowController controller(std::move(backend));
        controller.showOrOpen();
        QCOMPARE(fake->windowsCreated, 1);
        QCOMPARE(fake->navigations, 1);
        QCOMPARE(fake->requested, QUrl("https://godroll.tv/my-inventory?source=app"));
        QCOMPARE(fake->foregroundRequests, 1);
    }

    void repeatedPressesDuringLoadingReuseOneWindowAndRequest() {
        auto backend = std::make_unique<FakeWindowBackend>();
        auto *fake = backend.get();
        AppWindowController controller(std::move(backend));
        for (int i = 0; i < 200; ++i)
            controller.showOrOpen();
        QCOMPARE(fake->windowsCreated, 1);
        QCOMPARE(fake->navigations, 1);
        QCOMPARE(fake->foregroundRequests, 200);
    }

    void sameInventoryPreservesFiltersAndDoesNotReload() {
        auto backend = std::make_unique<FakeWindowBackend>();
        auto *fake = backend.get();
        fake->exists = true;
        fake->current = QUrl("https://godroll.tv/my-inventory/?character=123#weapons");
        AppWindowController controller(std::move(backend));
        controller.showOrOpen();
        QCOMPARE(fake->navigations, 0);
        QCOMPARE(fake->foregroundRequests, 1);
    }

    void differentPageNavigatesInSameWindow() {
        auto backend = std::make_unique<FakeWindowBackend>();
        auto *fake = backend.get();
        fake->exists = true;
        fake->current = QUrl("https://godroll.tv/123?source=app");
        AppWindowController controller(std::move(backend));
        controller.showOrOpen();
        QCOMPARE(fake->windowsCreated, 0);
        QCOMPARE(fake->navigations, 1);
        QCOMPARE(fake->requested.path(), QString("/my-inventory"));
    }

    void closeDuringLoadingReopensImmediately() {
        auto backend = std::make_unique<FakeWindowBackend>();
        auto *fake = backend.get();
        AppWindowController controller(std::move(backend));
        controller.showOrOpen();
        fake->visible = false;
        controller.showOrOpen();
        QVERIFY(fake->visible);
        QCOMPARE(fake->windowsCreated, 1);
        QCOMPARE(fake->navigations, 1);
        QCOMPARE(fake->foregroundRequests, 2);
    }

    void weaponsAndInventoryReuseIndependentWindows() {
        auto weaponsBackend = std::make_unique<FakeWindowBackend>();
        auto inventoryBackend = std::make_unique<FakeWindowBackend>();
        auto *weapons = weaponsBackend.get();
        auto *inventory = inventoryBackend.get();
        AppWindowController weaponController(std::move(weaponsBackend));
        AppWindowController inventoryController(std::move(inventoryBackend));
        QVERIFY(weaponController.openAppWindow(QUrl("https://godroll.tv/123?source=app")));
        inventoryController.toggle();
        QVERIFY(weapons->visible);
        QVERIFY(inventory->visible);
        QVERIFY(weaponController.openAppWindow(QUrl("https://godroll.tv/456?source=app")));
        inventory->foreground = false;
        QCOMPARE(inventory->requested.path(), QString("/my-inventory"));
        QCOMPARE(inventory->navigations, 1);
        inventoryController.toggle();
        QVERIFY(inventory->visible);
        QVERIFY(inventory->foreground);
        QCOMPARE(inventory->closeRequests, 0);
        inventoryController.toggle();
        QVERIFY(!inventory->visible);
        QVERIFY(weapons->visible);
        QCOMPARE(weapons->requested.path(), QString("/456"));
        inventoryController.toggle();
        QCOMPARE(weapons->windowsCreated, 1);
        QCOMPARE(inventory->windowsCreated, 1);
        QCOMPARE(weapons->navigations, 2);
        QCOMPARE(inventory->navigations, 1);
    }

    void failedLoadCanBeRetriedWithoutRecreatingWindow() {
        auto backend = std::make_unique<FakeWindowBackend>();
        auto *fake = backend.get();
        AppWindowController controller(std::move(backend));
        controller.showOrOpen();
        fake->loading = false;
        fake->current = {};
        controller.showOrOpen();
        QCOMPARE(fake->windowsCreated, 1);
        QCOMPARE(fake->navigations, 2);
    }

    void invalidOriginsAreRejected() {
        auto backend = std::make_unique<FakeWindowBackend>();
        auto *fake = backend.get();
        AppWindowController controller(std::move(backend));
        QSignalSpy errors(&controller, &AppWindowController::errorOccurred);
        for (const auto &url : {"file:///test", "https://godroll.tv.evil.test/", "http://godroll.tv/", "https://user@godroll.tv/", "https://godroll.tv:444/"})
            QVERIFY(!controller.openAppWindow(QUrl(url)));
        QCOMPARE(errors.count(), 5);
        QCOMPARE(fake->windowsCreated, 0);
    }

    void creationFailureCanBeRetried() {
        auto backend = std::make_unique<FakeWindowBackend>();
        auto *fake = backend.get();
        fake->available = false;
        AppWindowController controller(std::move(backend));
        QSignalSpy errors(&controller, &AppWindowController::errorOccurred);
        controller.showOrOpen();
        QCOMPARE(errors.count(), 1);
        fake->available = true;
        controller.showOrOpen();
        QCOMPARE(fake->windowsCreated, 1);
    }

    void shortcutPoliciesAndCrossActionConflicts() {
#ifdef Q_OS_WIN
        GlobalHotkey launcher("testLauncherShortcut", "Ctrl+Alt+Shift+F22", false);
        GlobalHotkey appWindow("testAppWindowShortcut", "Ctrl+Alt+Shift+F23", true);
        launcher.suspendForShortcutCapture();
        appWindow.suspendForShortcutCapture();
        QString message;
        QVERIFY(!launcher.validateShortcut("Shift+Tab", message));
        QVERIFY(!appWindow.validateShortcut("Tab", message));
        QVERIFY(!appWindow.validateShortcut("Esc", message));
        QVERIFY(!appWindow.validateShortcut("G", message));
        QVERIFY(!appWindow.validateShortcut(launcher.shortcutText(), message));
        QVERIFY(message.contains("another Godroll.tv action"));
        QCOMPARE(appWindow.shortcutFromKey(Qt::Key_Backtab, Qt::ShiftModifier), QString("Shift+Tab"));
        const bool available = appWindow.validateShortcut("Shift+Tab", message);
        QVERIFY(available || message == "This shortcut is already in use. Choose another one.");
#endif
    }
};

QTEST_GUILESS_MAIN(AppWindowTests)
#include "app_window_tests.moc"
