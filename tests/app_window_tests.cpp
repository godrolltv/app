#include <QtTest>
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


class AppWindowTests : public QObject {
    Q_OBJECT
private slots:
    void clearedDefaultShortcutStaysUnassignedAfterResumeAndRestart() {
#ifdef Q_OS_WIN
        const QString key("testClearShortcut");
        LauncherSettings settings;
        settings.remove(key);
        {
            GlobalHotkey shortcut(key, "Ctrl+Alt+Shift+F20", true);
            shortcut.suspendForShortcutCapture();
            shortcut.setGameSuspended(true);
            shortcut.clearShortcut();
            shortcut.resumeAfterShortcutCapture();
            shortcut.setGameSuspended(false);
            QVERIFY(shortcut.shortcutText().isEmpty());
            QVERIFY(!shortcut.isRegistered());
            QVERIFY(shortcut.lastErrorMessage().isEmpty());
        }
        GlobalHotkey restored(key, "Ctrl+Alt+Shift+F20", true);
        QVERIFY(restored.shortcutText().isEmpty());
        QVERIFY(!restored.isRegistered());
        settings.remove(key);
#endif
    }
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
        // Closing Settings must not restore a shortcut while the game is absent.
        shortcut.setGameSuspended(true);
        QVERIFY(available());
        shortcut.suspendForShortcutCapture();
        shortcut.setSettingsFocusSuspended(true);
        shortcut.resumeAfterShortcutCapture();
        shortcut.setSettingsFocusSuspended(false);
        QVERIFY(available());
        shortcut.setGameSuspended(false);
        QVERIFY(!available());
#endif
    }















};

QTEST_GUILESS_MAIN(AppWindowTests)
#include "app_window_tests.moc"
