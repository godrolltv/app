#pragma once

#include "launchersettings.h"

// Native chrome is the shipped implementation. Re-enabling custom chrome
// requires an explicit source change, not a saved setting or environment flag.
inline constexpr bool CustomBrowserWindowEnabled = false;

inline bool customBrowserWindowAvailable() {
    return CustomBrowserWindowEnabled;
}

inline bool customBrowserWindowEnabled() {
    return customBrowserWindowAvailable() &&
        LauncherSettings().value("customBrowserWindow", true).toBool();
}
