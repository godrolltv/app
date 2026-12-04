#ifndef BROWSERLAUNCHER_H
#define BROWSERLAUNCHER_H

#include <QUrl>

// Returns false when the default browser does not support Chrome app mode,
// or Chrome could not start. The caller then opens the system browser.
bool tryOpenBrowserAppWindow(const QUrl &url);

#endif
