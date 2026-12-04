#include "appwindowcontroller.h"

#include <QUrlQuery>
#include <QRegularExpression>
#include <algorithm>

namespace {
bool sameDestination(const QUrl &current, const QUrl &target)
{
    if (current.scheme() != target.scheme() || current.host() != target.host() ||
        current.port() != target.port())
        return false;
    auto path = [](const QUrl &url) {
        QString result = url.path();
        while (result.size() > 1 && result.endsWith('/'))
            result.chop(1);
        return result;
    };
    const QString targetPath = path(target);
    const QString currentPath = path(current);
    static const QRegularExpression hashOnlyPath(QStringLiteral("^/[0-9]+$"));
    const bool sameWeapon = hashOnlyPath.match(targetPath).hasMatch() &&
        currentPath.startsWith(targetPath + '/');
    if (currentPath != targetPath && !sameWeapon)
        return false;
    QUrlQuery query(target);
    query.removeAllQueryItems("source");
    // Reopening Inventory preserves its current filters and scroll.
    if (!query.isEmpty()) {
        QUrlQuery currentQuery(current);
        currentQuery.removeAllQueryItems("source");
        auto expected = query.queryItems();
        auto actual = currentQuery.queryItems();
        std::sort(expected.begin(), expected.end());
        std::sort(actual.begin(), actual.end());
        if (expected != actual)
            return false;
    }
    return target.fragment().isEmpty() || current.fragment() == target.fragment();
}
}

AppWindowController::AppWindowController(std::unique_ptr<AppWindowBackend> backend,
                                       QObject *parent)
    : QObject(parent), m_backend(std::move(backend))
{
}

bool AppWindowController::openAppWindow(const QUrl &url)
{
    if (!url.isValid() || url.scheme() != "https" || url.host() != "godroll.tv" ||
        !url.userInfo().isEmpty() || url.port(443) != 443) {
        emit errorOccurred("This link cannot be opened in the Godroll.tv app window.");
        return false;
    }
    if (!m_backend || !m_backend->ensureWindow()) {
        emit errorOccurred("The Godroll.tv app window couldn't open. Please try again.");
        return false;
    }
    const QUrl activeUrl = m_backend->isLoading()
        ? m_backend->requestedUrl() : m_backend->currentUrl();
    if (!sameDestination(activeUrl, url))
        m_backend->navigate(url);
    m_backend->showMaximizedAndActivate();
    return true;
}

void AppWindowController::showOrOpen()
{
    openAppWindow(QUrl("https://godroll.tv/my-inventory?source=app"));
}

void AppWindowController::handleInventoryShortcut(
    bool inAppBrowser, const std::function<void(const QUrl &)> &openExternal)
{
    // External mode never queries, creates, raises or closes an owned window,
    // even if one remains open from an earlier in-app session.
    if (!inAppBrowser) {
        openExternal(QUrl("https://godroll.tv/my-inventory?source=app"));
        return;
    }
    toggle();
}

void AppWindowController::toggle()
{
    if (m_backend && m_backend->isVisible()) {
        if (m_backend->isForeground())
            m_backend->closeWindow();
        else
            m_backend->showMaximizedAndActivate();
        return;
    }
    showOrOpen();
}
