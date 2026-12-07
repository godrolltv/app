#pragma once

#include "launchersettings.h"

inline constexpr bool CustomBrowserWindowEnabled = true;

inline bool customBrowserWindowAvailable() {
    return CustomBrowserWindowEnabled;
}

inline bool customBrowserWindowEnabled() {
    return customBrowserWindowAvailable() &&
        LauncherSettings().value("customBrowserWindow", true).toBool();
}

inline int browserWindowMargin() {
    return qMax(0, LauncherSettings().value("browserWindowMargin", 16).toInt());
}

inline int browserWindowHorizontalMargin() {
    return qMax(0, LauncherSettings().value("browserWindowHorizontalMargin", browserWindowMargin()).toInt());
}

inline int browserWindowVerticalMargin() {
    return qMax(0, LauncherSettings().value("browserWindowVerticalMargin", browserWindowMargin()).toInt());
}

inline bool browserHeaderHidden() {
    return LauncherSettings().value("hideBrowserHeader", false).toBool();
}

inline bool browserTabsEnabled() {
    return LauncherSettings().value("tabbedBrowsing", true).toBool();
}

inline qreal browserWindowOpacity() {
    return qBound(30.0, LauncherSettings().value("browserWindowOpacity", 100.0).toDouble(), 100.0);
}
