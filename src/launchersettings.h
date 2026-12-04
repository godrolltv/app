#pragma once

#include <QSettings>

#ifdef GODROLL_TEST_SETTINGS
#include <QDir>
#include <QTemporaryDir>

inline QString isolatedLauncherSettingsPath()
{
    // One shared store per test process, never the user's registry or INI file.
    static QTemporaryDir storage(QDir::tempPath() + "/godroll-settings-tests-XXXXXX");
    if (!storage.isValid())
        qFatal("Cannot create isolated launcher test settings");
    return storage.filePath("settings.ini");
}
#endif

class LauncherSettings : public QSettings
{
public:
    LauncherSettings()
#ifdef GODROLL_TEST_SETTINGS
        : QSettings(isolatedLauncherSettingsPath(), QSettings::IniFormat)
#else
        : QSettings(QSettings::NativeFormat, QSettings::UserScope,
                    "Godroll.tv", "GodrollLauncher")
#endif
    {
#ifdef GODROLL_TEST_SETTINGS
        setFallbacksEnabled(false);
#endif
    }
};
