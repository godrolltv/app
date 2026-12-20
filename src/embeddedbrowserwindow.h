#ifndef EMBEDDEDBROWSERWINDOW_H
#define EMBEDDEDBROWSERWINDOW_H

#include "appwindowcontroller.h"
#include <functional>

bool isInternalBrowserUrl(const QUrl &url);

// Injectable at the backend boundary so URL routing can be tested without
// launching the user's default browser or contacting external websites.
struct BrowserNavigationPolicy {
    std::function<bool(const QUrl &)> isInternal;
    std::function<bool(const QUrl &)> openExternal;
    // Temporarily keep HTTP(S) navigation in-app, including OAuth redirects.
    bool routeExternalLinks = false;
    QUrl inventoryOrigin = QUrl("https://godroll.tv");
};

std::unique_ptr<AppWindowBackend> createEmbeddedBrowserBackend(BrowserNavigationPolicy policy = {});

struct EmbeddedBrowserBackends {
    std::unique_ptr<AppWindowBackend> weapons;
    std::unique_ptr<AppWindowBackend> inventory;
    std::unique_ptr<AppWindowBackend> tabs;
};

// Separate windows, one persistent login/cookie profile.
EmbeddedBrowserBackends createEmbeddedBrowserBackends(BrowserNavigationPolicy policy = {});

#endif
