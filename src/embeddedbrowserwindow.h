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
};

std::unique_ptr<AppWindowBackend> createEmbeddedBrowserBackend(BrowserNavigationPolicy policy = {});

struct EmbeddedBrowserBackends {
    std::unique_ptr<AppWindowBackend> weapons;
    std::unique_ptr<AppWindowBackend> inventory;
};

// Separate windows, one persistent login/cookie profile.
EmbeddedBrowserBackends createEmbeddedBrowserBackends(BrowserNavigationPolicy policy = {});

#endif
