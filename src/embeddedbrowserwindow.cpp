#include "embeddedbrowserwindow.h"
#include "browsertitlebar.h"
#include "browserresize.h"
#include "browsermaximizeoverlay.h"
#include "browserwindowpreferences.h"

#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QDesktopServices>
#include <QIcon>
#include <QLabel>
#include <QMainWindow>
#include <QPushButton>
#include <QShortcut>
#include <QResizeEvent>
#include <QMoveEvent>
#include <QMouseEvent>
#include <QPainterPath>
#include <QScreen>
#include <QStyle>
#include <QVariantAnimation>
#include <QWindow>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QWindowStateChangeEvent>
#include <QTimer>
#include <QHideEvent>
#include <QFile>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QElapsedTimer>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <QWebEnginePage>
#include <QWebEngineLoadingInfo>
#include <QWebEngineProfile>
#include <QWebEngineSettings>
#include <QWebEngineView>

#ifdef Q_OS_WIN
#include <Windows.h>
#include <windowsx.h>
#endif

bool isInternalBrowserUrl(const QUrl &url)
{
    if (url == QUrl("about:blank")) return true;
    if (!url.isValid() || url.scheme() != "https" ||
        url.port(443) != 443 || !url.userInfo().isEmpty()) return false;

    // OAuth starts at www.bungie.net/en/OAuth/Authorize and may navigate
    // elsewhere on Bungie during sign-in. Match exact origins, not URL prefixes
    // or arbitrary subdomains. Popups use this same navigation policy.
    const QString host = url.host();
    if (host == "godroll.tv" || host == "www.bungie.net" || host == "bungie.net")
        return true;

    // Dedicated identity origins need their multi-step sign-in routes (including
    // MFA), not just the initial authorize endpoint. Never wildcard a provider.
    if (host == "ca.account.sony.com" || host == "my.account.sony.com" ||
        host == "id.sonyentertainmentnetwork.com" || host == "login.live.com" ||
        host == "account.live.com" || host == "id.twitch.tv") return true;

    // Providers that also host public content are restricted to auth routes.
    const QString path = url.adjusted(QUrl::NormalizePathSegments).path();
    const auto within = [&path](const QString &root) {
        return path == root || path.startsWith(root + '/');
    };
    if (host == "steamcommunity.com") return within("/openid") || within("/login");
    if (host == "www.epicgames.com" || host == "accounts.epicgames.com") return within("/id");
    if (host == "www.twitch.tv" || host == "passport.twitch.tv") return within("/login");
    return false;
}

namespace {
bool isExternalWebUrl(const QUrl &url) {
    return url.isValid() && (url.scheme() == "https" || url.scheme() == "http") &&
           !url.host().isEmpty() && url.userInfo().isEmpty();
}

BrowserNavigationPolicy resolvedPolicy(BrowserNavigationPolicy policy) {
    if (!policy.isInternal) policy.isInternal = isInternalBrowserUrl;
    if (!policy.openExternal) policy.openExternal = QDesktopServices::openUrl;
    return policy;
}

// Raised above the WebEngine surface so all edges, not only the title bar or
// bottom-right grip, can initiate the platform's native resize operation.
class ResizeHandle final : public QWidget {
public:
    ResizeHandle(Qt::Edges edges, QWidget *owner) : QWidget(owner), m_edges(edges) {
        setObjectName(QString("browserResize%1").arg(int(edges)));
        const bool horizontal = edges.testFlag(Qt::LeftEdge) || edges.testFlag(Qt::RightEdge);
        const bool vertical = edges.testFlag(Qt::TopEdge) || edges.testFlag(Qt::BottomEdge);
        setCursor(horizontal && vertical
            ? ((edges.testFlag(Qt::LeftEdge) == edges.testFlag(Qt::TopEdge)) ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor)
            : horizontal ? Qt::SizeHorCursor : Qt::SizeVerCursor);
        setFocusPolicy(Qt::NoFocus);
        setMouseTracking(true);
        const bool topCorner = edges.testFlag(Qt::TopEdge) && horizontal;
        if (topCorner) {
            const int sideX = edges.testFlag(Qt::LeftEdge) ? 0 : BrowserResize::Corner - BrowserResize::Edge;
            setMask(QRegion(0, 0, BrowserResize::Corner, BrowserResize::Edge) |
                    QRegion(sideX, 0, BrowserResize::Edge, BrowserResize::Corner));
        }
    }
protected:
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton && window()->windowHandle()) {
            window()->windowHandle()->startSystemResize(m_edges);
            event->accept();
        }
    }
private:
    Qt::Edges m_edges;
};

class BrowserPage final : public QWebEnginePage {
public:
    BrowserPage(QWebEngineProfile *profile, BrowserNavigationPolicy policy, QObject *parent)
        : QWebEnginePage(profile, parent), m_policy(std::move(policy)) {}
    bool rejectedNavigation() const { return m_rejectedNavigation; }
    std::function<void()> onExternalNavigation;

protected:
    bool acceptNavigationRequest(const QUrl &url, NavigationType, bool isMainFrame) override
    {
        // Subframes and network resources are not user page navigation.
        if (!isMainFrame) return true;
        m_rejectedNavigation = !m_policy.isInternal(url);
        if (!m_rejectedNavigation) return true;
        if (isExternalWebUrl(url)) {
            if (!m_policy.openExternal(url))
                qWarning() << "Godroll.tv couldn't open the link in the default browser.";
            if (onExternalNavigation) onExternalNavigation();
        }
        // Never dispatch file, javascript, or arbitrary OS protocols.
        return false;
    }
private:
    BrowserNavigationPolicy m_policy;
    bool m_rejectedNavigation = false;
};

class BrowserView final : public QWebEngineView {
public:
    BrowserView(QWebEngineProfile *profile, BrowserNavigationPolicy policy, QWidget *parent = nullptr)
        : QWebEngineView(parent), m_policy(std::move(policy))
    {
        auto *browserPage = new BrowserPage(profile, m_policy, this);
        setPage(browserPage);
        browserPage->onExternalNavigation = [this]() {
            if (isWindow() && parentWidget()) deleteLater();
        };
        page()->setBackgroundColor(QColor("#1a1a1a"));
        settings()->setAttribute(QWebEngineSettings::LocalContentCanAccessFileUrls, false);
        settings()->setAttribute(QWebEngineSettings::LocalContentCanAccessRemoteUrls, false);
        connect(page(), &QWebEnginePage::windowCloseRequested, this, [this]() {
            window()->close();
        });
    }

protected:
    QWebEngineView *createWindow(QWebEnginePage::WebWindowType) override
    {
        // Resolve the popup's destination before showing it. External targets
        // go to the default browser without flashing an empty internal window.
        auto *popup = new BrowserView(page()->profile(), m_policy, window());
        popup->setWindowFlags(Qt::Dialog);
        popup->setAttribute(Qt::WA_DeleteOnClose);
        popup->resize(900, 720);
        popup->setWindowTitle("Godroll.tv");
        connect(popup, &QWebEngineView::urlChanged, popup, [popup](const QUrl &url) {
            if (url != QUrl("about:blank") && popup->m_policy.isInternal(url)) popup->show();
        });
        connect(popup, &QWebEngineView::titleChanged, popup, &QWidget::setWindowTitle);
        return popup;
    }
private:
    BrowserNavigationPolicy m_policy;
};

class BrowserWindow final : public QMainWindow {
public:
    BrowserWindow(QWebEngineProfile *profile, BrowserNavigationPolicy policy, const QString &name, const QString &title)
        : m_view(new BrowserView(profile, std::move(policy), this)), m_stack(new QStackedWidget(this))
    {
        if (m_customWindow) setWindowFlag(Qt::FramelessWindowHint);
        setMinimumSize(560, 360);
        setObjectName(name);
        setWindowTitle(title);
        connect(m_view, &QWebEngineView::titleChanged, this, &QWidget::setWindowTitle);
        setWindowIcon(QApplication::windowIcon());
        resize(1280, 800);
        m_stack->addWidget(m_view);

        auto *error = new QWidget(m_stack);
        error->setStyleSheet("background: #1a1a1a; color: white; font-family: 'Space Grotesk';");
        auto *layout = new QVBoxLayout(error);
        layout->setAlignment(Qt::AlignCenter);
        layout->setSpacing(16);
        auto *message = new QLabel("Godroll.tv couldn't load. Check your connection and try again.", error);
        message->setAlignment(Qt::AlignCenter);
        message->setWordWrap(true);
        layout->addWidget(message);
        auto *retry = new QPushButton("Retry", error);
        retry->setFixedSize(112, 36);
        retry->setCursor(Qt::PointingHandCursor);
        retry->setStyleSheet("QPushButton { background: #09d7d0; color: #1a1a1a; border: 0; border-radius: 8px; font-weight: 700; } QPushButton:hover { background: #0bc5bf; } QPushButton:focus { border: 2px solid white; }");
        layout->addWidget(retry, 0, Qt::AlignHCenter);
        auto *close = new QPushButton("Close", error);
        close->setFixedSize(112, 36);
        close->setCursor(Qt::PointingHandCursor);
        close->setStyleSheet("QPushButton { background: #252525; border: 1px solid #555555; border-radius: 8px; } QPushButton:hover { background: #333333; } QPushButton:focus { border-color: white; }");
        layout->addWidget(close, 0, Qt::AlignHCenter);
        connect(close, &QPushButton::clicked, this, &QWidget::close);
        connect(retry, &QPushButton::clicked, this, [this]() { navigate(m_requestedUrl); });
        m_stack->addWidget(error);
        auto *container = new QWidget(this);
        auto *contentLayout = new QVBoxLayout(container);
        contentLayout->setContentsMargins(0, 0, 0, 0);
        contentLayout->setSpacing(0);
        auto *titleBar = new BrowserTitleBar(this);
        titleBar->setMaximizeHandler([this]() { toggleMaximizedAnimated(); });
        titleBar->setBeforeMoveHandler([this]() { finishMaximizeTransition(); });
        contentLayout->addWidget(titleBar);
        titleBar->setVisible(m_customWindow);
        connect(m_view, &QWebEngineView::titleChanged, titleBar, [this, titleBar](const QString &pageTitle) {
            if (!m_loading) titleBar->setPageTitle(pageTitle);
        });
        auto *origin = new QLabel(container);
        origin->setObjectName("browserOrigin");
        origin->setTextFormat(Qt::PlainText);
        origin->setStyleSheet("background: #252525; color: white; padding: 10px 16px; font-family: 'Space Grotesk';");
        origin->hide();
        contentLayout->addWidget(origin);
        contentLayout->addWidget(m_stack, 1);
        setCentralWidget(container);
        if (m_customWindow) {
            for (const auto edges : {Qt::Edges(Qt::LeftEdge), Qt::Edges(Qt::RightEdge),
                     Qt::Edges(Qt::TopEdge), Qt::Edges(Qt::BottomEdge),
                     Qt::LeftEdge | Qt::TopEdge, Qt::RightEdge | Qt::TopEdge,
                     Qt::LeftEdge | Qt::BottomEdge, Qt::RightEdge | Qt::BottomEdge})
                m_resizeHandles.append(new ResizeHandle(edges, this));
        }
        m_visibility.setObjectName("browserVisibilityAnimation");
        m_visibility.setParent(this);
        connect(&m_visibility, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
            m_progress = value.toReal();
            applyVisibilityFrame();
        });
        connect(&m_visibility, &QVariantAnimation::finished, this, [this]() { finishVisibility(); });
        m_maximizeAnimation.setObjectName("browserMaximizeAnimation");
        m_maximizeAnimation.setParent(this);
        m_maximizeAnimation.setDuration(180);
        m_maximizeAnimation.setEasingCurve(QEasingCurve::OutCubic);
        connect(&m_maximizeAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
            if (m_maximizePending && m_maximizeOverlay)
                m_maximizeOverlay->setFrame(value.toRect());
        });
        connect(&m_maximizeAnimation, &QVariantAnimation::finished, this, [this]() { finishMaximizeTransition(); });
        m_maximizeDeadline.setObjectName("browserMaximizeDeadline");
        m_maximizeDeadline.setParent(this);
        m_maximizeDeadline.setSingleShot(true);
        m_maximizeDeadline.setInterval(350);
        connect(&m_maximizeDeadline, &QTimer::timeout, this, [this]() { finishMaximizeTransition(); });
        connect(m_view, &QWebEngineView::urlChanged, origin, [origin](const QUrl &url) {
            const bool trusted = url.scheme() == "https" && url.host() == "godroll.tv" &&
                                 url.port(443) == 443 && url.userInfo().isEmpty();
            origin->setVisible(!trusted && url != QUrl("about:blank") && !url.isEmpty());
            origin->setText("Browsing: " + url.toString(QUrl::RemoveUserInfo | QUrl::RemovePath |
                                                        QUrl::RemoveQuery | QUrl::RemoveFragment));
        });
        connect(m_view->page(), &QWebEnginePage::loadingChanged, this,
                [this, error, titleBar](const QWebEngineLoadingInfo &info) {
            switch (info.status()) {
            case QWebEngineLoadingInfo::LoadStartedStatus:
                m_routerPending = false;
                m_loading = true;
                titleBar->setPageTitle({});
                m_requestedUrl = info.url();
                m_stack->setCurrentWidget(m_view);
                break;
            case QWebEngineLoadingInfo::LoadStoppedStatus:
                if (static_cast<BrowserPage *>(m_view->page())->rejectedNavigation()) {
                    m_loading = false;
                    m_requestedUrl = m_view->url();
                    titleBar->setPageTitle(m_view->title());
                    break;
                }
                // Replacing an in-progress navigation is not a connection
                // failure, and must not replace it with an error.
                if (info.url() == m_requestedUrl)
                    m_loading = false;
                break;
            case QWebEngineLoadingInfo::LoadSucceededStatus:
                m_loading = false;
                m_failed = false;
                m_stack->setCurrentWidget(m_view);
                titleBar->setPageTitle(m_view->title());
                break;
            case QWebEngineLoadingInfo::LoadFailedStatus:
                m_routerPending = false;
                m_loading = false;
                if (static_cast<BrowserPage *>(m_view->page())->rejectedNavigation()) {
                    // Handing a link to the OS is not a page-load error.
                    m_requestedUrl = m_view->url();
                    titleBar->setPageTitle(m_view->title());
                    break;
                }
                m_failed = true;
                m_stack->setCurrentWidget(error);
                break;
            }
        });
        connect(m_view->page(), &QWebEnginePage::renderProcessTerminated, this,
                [this, error](QWebEnginePage::RenderProcessTerminationStatus, int) {
            m_routerPending = false;
            m_loading = false;
            m_failed = true;
            m_stack->setCurrentWidget(error);
        });
        auto *closeShortcut = new QShortcut(QKeySequence("Ctrl+W"), this);
        connect(closeShortcut, &QShortcut::activated, this, &QWidget::close);
        auto *reloadShortcut = new QShortcut(this);
        reloadShortcut->setObjectName("browserReload");
        reloadShortcut->setKeys({QKeySequence(Qt::Key_F5), QKeySequence("Ctrl+R")});
        reloadShortcut->setAutoRepeat(false);
        connect(reloadShortcut, &QShortcut::activated, m_view, &QWebEngineView::reload);
        auto *hardReloadShortcut = new QShortcut(this);
        hardReloadShortcut->setObjectName("browserHardReload");
        // Qt maps Ctrl to Command on macOS; Meta also supports Command keys
        // presented as Meta by keyboards on Windows.
        hardReloadShortcut->setKeys({QKeySequence("Ctrl+Shift+R"), QKeySequence("Meta+Shift+R"),
                                     QKeySequence("Ctrl+F5"), QKeySequence("Shift+F5"),
                                     QKeySequence("Shift+R")});
        hardReloadShortcut->setAutoRepeat(false);
        connect(hardReloadShortcut, &QShortcut::activated, m_view, [this]() {
            m_view->page()->triggerAction(QWebEnginePage::ReloadAndBypassCache);
        });
        m_saveGeometryTimer.setParent(this);
        m_saveGeometryTimer.setSingleShot(true);
        m_saveGeometryTimer.setInterval(250);
        connect(&m_saveGeometryTimer, &QTimer::timeout, this, [this]() {
            if (!isVisible() || isMaximized() || isMinimized() || isFullScreen() ||
                m_maximizePending || m_applyingMaximize || m_applyingVisibility) return;
#ifdef Q_OS_WIN
            if (QGuiApplication::platformName() == "windows") {
                const auto hwnd = reinterpret_cast<HWND>(winId());
                if (IsZoomed(hwnd) || IsIconic(hwnd)) return;
            }
#endif
            m_maximizeRestoreBounds = geometry();
            m_hasRestoreBounds = true;
            traceWindowState("save-settled-normal");
            saveRestoredGeometry();
        });
        // Each browser remembers its own normal bounds across app restarts.
        // A default seeded for hidden warm-up is not a saved user selection.
        m_savedRestoreBounds = LauncherSettings().value(restoreGeometryKey()).toRect();
        m_hasRestoreBounds = m_savedRestoreBounds.isValid();
        // Older builds could save the maximized work area as normal geometry.
        // Migrate only that exact unverified value; keep genuine user sizes.
        if (!LauncherSettings().value(restoreGeometryKey() + "Verified", false).toBool()) {
            for (const auto *display : QGuiApplication::screens())
                if (m_savedRestoreBounds == display->availableGeometry()) m_hasRestoreBounds = false;
        }
        m_maximizeRestoreBounds = m_hasRestoreBounds ? onScreenBounds(m_savedRestoreBounds)
            : BrowserResize::defaultRestoredBounds(screen()->availableGeometry());
        {
            QScopedValueRollback<bool> guard(m_applyingMaximize, true);
            setMinimumSize(qMin(560, m_maximizeRestoreBounds.width()), qMin(360, m_maximizeRestoreBounds.height()));
            setGeometry(m_maximizeRestoreBounds);
        }
    }

    ~BrowserWindow() override {
        saveRestoredGeometry();
    }

    void navigate(const QUrl &url)
    {
        const bool useRouter = !m_loading && !m_failed &&
            isGodrollOrigin(m_view->url()) && isGodrollOrigin(url);
        const quint64 request = ++m_routerRequest;
        m_routerPending = false;
        m_requestedUrl = url;
        m_failed = false;
        m_stack->setCurrentWidget(m_view);
        if (!useRouter) {
            loadDocument(url);
            return;
        }

        m_routerPending = true;
        m_routerDeadline.restart();
        const QString destination = url.path(QUrl::FullyEncoded) +
            (url.hasQuery() ? "?" + url.query(QUrl::FullyEncoded) : QString()) +
            (url.hasFragment() ? "#" + url.fragment(QUrl::FullyEncoded) : QString());
        const QString arguments = QString::fromUtf8(QJsonDocument(QJsonArray{
            QString::number(request), destination}).toJson(QJsonDocument::Compact));
        const QString script = QStringLiteral(
            "(() => { if (location.origin !== 'https://godroll.tv') return false; "
            "const b = window.__godrollLauncherNavigation; "
            "try { return b?.version === 1 && b.navigate(...%1) === true; } "
            "catch (_) { return false; } })()").arg(arguments);
        const QPointer<BrowserWindow> guard(this);
        m_view->page()->runJavaScript(script, [guard, request, url](const QVariant &result) {
            if (!guard || !guard->m_routerPending || guard->m_routerRequest != request) return;
            if (!result.toBool()) guard->loadDocument(url);
            else guard->pollRouterNavigation(request, url);
        });
        // Also covers an unresponsive renderer that never calls us back.
        QTimer::singleShot(8000, this, [this, request, url]() {
            if (m_routerPending && m_routerRequest == request) loadDocument(url);
        });
    }

    static bool isGodrollOrigin(const QUrl &url) {
        return url.isValid() && url.scheme() == "https" && url.host() == "godroll.tv" &&
            url.port(443) == 443 && url.userInfo().isEmpty();
    }

    void loadDocument(const QUrl &url) {
        m_routerPending = false;
        m_loading = true;
        m_view->setUrl(url);
    }

    void pollRouterNavigation(quint64 request, const QUrl &url) {
        if (!m_routerPending || m_routerRequest != request) return;
        const QPointer<BrowserWindow> guard(this);
        const QString script = QStringLiteral(
            "(() => { if (location.origin !== 'https://godroll.tv') return 'failed'; "
            "try { return window.__godrollLauncherNavigation?.status('%1') || 'failed'; } "
            "catch (_) { return 'failed'; } })()").arg(request);
        m_view->page()->runJavaScript(script, [guard, request, url](const QVariant &result) {
            if (!guard || !guard->m_routerPending || guard->m_routerRequest != request) return;
            if (result.toString() == "complete") {
                guard->m_routerPending = false;
            } else if (result.toString() != "pending" || guard->m_routerDeadline.elapsed() >= 8000) {
                guard->loadDocument(url);
            } else {
                QTimer::singleShot(100, guard.data(), [guard, request, url]() {
                    if (guard) guard->pollRouterNavigation(request, url);
                });
            }
        });
    }

    QUrl currentUrl() const { return m_failed ? QUrl() : m_view->url(); }
    QUrl requestedUrl() const { return m_requestedUrl; }
    bool isLoading() const { return m_loading || m_routerPending; }
    void focusPage() { m_view->setFocus(Qt::OtherFocusReason); }
    bool wantsVisible() const { return m_targetVisible && isVisible() && !isMinimized(); }

    void reveal()
    {
        if (m_targetVisible && isVisible() && !isMinimized()) {
            finishMaximizeTransition();
            setWindowOpacity(1);
            constrainRestoredWindow();
            return; // Raising an existing window must preserve the user's size.
        }
        const bool reversing = m_visibility.state() == QAbstractAnimation::Running;
        m_visibility.stop();
        if (!reversing) m_progress = 0;
        m_targetVisible = true;
        {
            QScopedValueRollback<bool> guard(m_applyingVisibility, true);
            applyVisibilityFrame();
            prepareNativeFrame();
            if (!m_everShown) {
                m_everShown = true;
                showMaximized();
            } else {
                if (isMinimized()) setWindowState(m_restoreState);
                constrainRestoredWindow();
                show();
            }
        }
        animateVisibility();
    }

protected:
    void hideEvent(QHideEvent *event) override {
        QMainWindow::hideEvent(event);
        // Also clean up if the OS hides the owner instead of using closeEvent.
        if (!m_applyingMaximize) finishMaximizeTransition();
    }
    void resizeEvent(QResizeEvent *event) override
    {
        QMainWindow::resizeEvent(event);
        traceWindowState("resize-event");
        rememberRestoredGeometry();
        updateWindowShape();
        updateResizeHandles();
    }

    void moveEvent(QMoveEvent *event) override
    {
        QMainWindow::moveEvent(event);
        traceWindowState("move-event");
        rememberRestoredGeometry();
    }

    void changeEvent(QEvent *event) override
    {
        QMainWindow::changeEvent(event);
        if (event->type() == QEvent::WindowStateChange) {
            const auto oldState = static_cast<QWindowStateChangeEvent *>(event)->oldState();
            traceWindowState("state-event", int(oldState));
            if (m_maximizePending && !m_applyingMaximize && isMinimized() &&
                !oldState.testFlag(Qt::WindowMinimized)) {
                finishMaximizeTransition(true);
                return;
            }
            // During a snapshot restore the real window intentionally remains
            // maximized. Focus/repeated state notifications are not a new
            // maximize request and must not replace the pending restore target.
            if (m_maximizePending && !m_applyingMaximize && isMaximized() &&
                !oldState.testFlag(Qt::WindowMaximized)) {
                m_maximizeTarget = true;
                traceWindowState("native-event-overrides-target");
                finishMaximizeTransition();
                return;
            }
            const auto restored = isMinimized()
                ? oldState : windowState();
            m_restoreState = restored & (Qt::WindowMaximized | Qt::WindowFullScreen);
            updateWindowShape();
            updateResizeHandles();
            if (!m_applyingVisibility && isMinimized() && m_visibility.state() == QAbstractAnimation::Running)
                cancelVisibilityForUser();
        }
    }

    void showEvent(QShowEvent *event) override
    {
        QMainWindow::showEvent(event);
        updateWindowShape();
        updateResizeHandles();
    }

private:
    void prepareNativeFrame() {
#ifdef Q_OS_WIN
        // Frameless Qt windows can lack WS_THICKFRAME. Hit-test codes alone
        // cannot make such a window resizable by the Windows window manager.
        if (m_customWindow && QGuiApplication::platformName() == "windows") {
            const auto hwnd = reinterpret_cast<HWND>(winId());
            const auto current = GetWindowLongPtr(hwnd, GWL_STYLE);
            const auto desired = current | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
            if (current != desired) {
                SetWindowLongPtr(hwnd, GWL_STYLE, desired);
                SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                    SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
            }
        }
#endif
    }

protected:
#ifdef Q_OS_WIN
    bool nativeEvent(const QByteArray &type, void *message, qintptr *result) override
    {
        if (!m_customWindow) return QMainWindow::nativeEvent(type, message, result);
        auto *msg = static_cast<MSG *>(message);
        if (msg->message == WM_GETMINMAXINFO) {
            MONITORINFO monitor{sizeof(MONITORINFO)};
            if (GetMonitorInfo(MonitorFromWindow(msg->hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) {
                auto *limits = reinterpret_cast<MINMAXINFO *>(msg->lParam);
                limits->ptMaxPosition = {monitor.rcWork.left - monitor.rcMonitor.left,
                                         monitor.rcWork.top - monitor.rcMonitor.top};
                limits->ptMaxSize = {monitor.rcWork.right - monitor.rcWork.left,
                                     monitor.rcWork.bottom - monitor.rcWork.top};
                limits->ptMinTrackSize = {qRound(minimumWidth() * devicePixelRatioF()),
                                          qRound(minimumHeight() * devicePixelRatioF())};
                *result = 0;
                return true;
            }
        }
        if (msg->message == WM_ENTERSIZEMOVE && m_visibility.state() == QAbstractAnimation::Running)
            cancelVisibilityForUser();
        if (msg->message == WM_ENTERSIZEMOVE && m_maximizePending) {
            finishMaximizeTransition();
        }
        if (msg->message == WM_SETCURSOR && !isMaximized() && !isFullScreen() &&
            m_visibility.state() != QAbstractAnimation::Running && !m_maximizePending) {
            LPCTSTR cursor = nullptr;
            switch (LOWORD(msg->lParam)) {
            case HTTOPLEFT: case HTBOTTOMRIGHT: cursor = IDC_SIZENWSE; break;
            case HTTOPRIGHT: case HTBOTTOMLEFT: cursor = IDC_SIZENESW; break;
            case HTLEFT: case HTRIGHT: cursor = IDC_SIZEWE; break;
            case HTTOP: case HTBOTTOM: cursor = IDC_SIZENS; break;
            }
            if (cursor) {
                SetCursor(LoadCursor(nullptr, cursor));
                *result = TRUE;
                return true;
            }
        }
        if (msg->message == WM_NCCALCSIZE && msg->wParam) {
            // rgrc[0] already describes the PROPOSED new window rectangle.
            // Preserve it: IsZoomed describes the current native state, which
            // may still be maximized during a restore calculation. Replacing
            // the proposed client rectangle with rcWork then gives a small
            // restored HWND a monitor-sized, offset client/input surface.
            // WM_GETMINMAXINFO sets the maximum bounds; returning zero here
            // removes the frame without imposing another geometry decision.
            *result = 0;
            return true;
        }
        if (msg->message == WM_NCHITTEST && !isMaximized() && !isFullScreen() &&
            m_visibility.state() != QAbstractAnimation::Running && !m_maximizePending) {
            RECT bounds;
            GetWindowRect(msg->hwnd, &bounds);
            const int x = GET_X_LPARAM(msg->lParam), y = GET_Y_LPARAM(msg->lParam);
            const auto dpr = devicePixelRatioF();
            const auto edges = BrowserResize::edgesAt(QPointF(x - bounds.left, y - bounds.top) / dpr,
                QSizeF(bounds.right - bounds.left, bounds.bottom - bounds.top) / dpr);
            if (edges) {
                const bool left = edges.testFlag(Qt::LeftEdge), right = edges.testFlag(Qt::RightEdge);
                const bool top = edges.testFlag(Qt::TopEdge), bottom = edges.testFlag(Qt::BottomEdge);
                *result = top ? (left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP)
                          : bottom ? (left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM)
                          : left ? HTLEFT : HTRIGHT;
                return true;
            }
        }
        return QMainWindow::nativeEvent(type, message, result);
    }
#endif

    void closeEvent(QCloseEvent *event) override
    {
        // A visibility toggle completes an explicitly requested maximize, but
        // never starts a resize transition or changes a settled window's size.
        finishMaximizeTransition();
        saveRestoredGeometry();
        // Retain one view and its session. No external-process discovery or
        // timeout is needed to reopen the browser after its window is closed.
        for (QWebEngineView *popup : findChildren<QWebEngineView *>()) {
            if (popup != m_view && popup->isWindow())
                popup->close();
        }
        event->ignore();
        if (!m_targetVisible) return;
        const bool reversing = m_visibility.state() == QAbstractAnimation::Running;
        m_visibility.stop();
        if (!reversing) m_progress = 1;
        m_targetVisible = false;
        applyVisibilityFrame();
        animateVisibility();
    }

private:
    void traceWindowState(const char *event, int oldState = -1) const {
        if (QDateTime::currentMSecsSinceEpoch() > m_traceUntil) return;
        const auto rectJson = [](const QRect &r) { return QJsonArray{r.x(), r.y(), r.width(), r.height()}; };
        QJsonObject entry{{"time", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
            {"event", event}, {"window", objectName()}, {"oldState", oldState},
            {"qtState", int(windowState())}, {"geometry", rectJson(geometry())},
            {"normalGeometry", rectJson(normalGeometry())}, {"restoreBounds", rectJson(m_maximizeRestoreBounds)},
            {"targetMaximized", m_maximizeTarget}, {"pending", m_maximizePending},
            {"applying", m_applyingMaximize}, {"visible", isVisible()}, {"dpr", devicePixelRatioF()}};
#ifdef Q_OS_WIN
        if (QGuiApplication::platformName() == "windows" && testAttribute(Qt::WA_WState_Created)) {
            const auto hwnd = reinterpret_cast<HWND>(winId());
            RECT windowRect{}, clientRect{};
            GetWindowRect(hwnd, &windowRect);
            GetClientRect(hwnd, &clientRect);
            entry["nativeMaximized"] = bool(IsZoomed(hwnd));
            entry["nativeWindow"] = QJsonArray{int(windowRect.left), int(windowRect.top),
                int(windowRect.right - windowRect.left), int(windowRect.bottom - windowRect.top)};
            entry["nativeClientSize"] = QJsonArray{int(clientRect.right), int(clientRect.bottom)};
        }
#endif
        const QString directory = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/diagnostics";
        if (!QDir().mkpath(directory)) return;
        QFile file(directory + "/browser-window-" + QString::number(QCoreApplication::applicationPid()) + ".jsonl");
        if (file.size() < 1024 * 1024 && file.open(QIODevice::WriteOnly | QIODevice::Append))
            file.write(QJsonDocument(entry).toJson(QJsonDocument::Compact) + '\n');
    }

    QString restoreGeometryKey() const {
        return "browserWindows/" + objectName() + "/normalGeometry";
    }

    void saveRestoredGeometry() {
        traceWindowState("save-request");
        m_saveGeometryTimer.stop();
        if (!m_hasRestoreBounds || !m_maximizeRestoreBounds.isValid() ||
            m_savedRestoreBounds == m_maximizeRestoreBounds) return;
        LauncherSettings settings;
        settings.setValue(restoreGeometryKey(), m_maximizeRestoreBounds);
        settings.setValue(restoreGeometryKey() + "Verified", true);
        settings.sync();
        if (settings.status() == QSettings::NoError)
            m_savedRestoreBounds = m_maximizeRestoreBounds;
        else
            qWarning() << "Godroll.tv couldn't save the browser window size.";
    }

    QRect onScreenBounds(const QRect &bounds) const {
        QList<QRect> workAreas;
        for (const auto *display : QGuiApplication::screens())
            workAreas.append(display->availableGeometry());
        return BrowserResize::constrainedBounds(bounds, workAreas);
    }

    void constrainRestoredWindow() {
        if (isMaximized() || isMinimized() || isFullScreen() || m_maximizePending) return;
        const QRect bounded = onScreenBounds(geometry());
        if (bounded == geometry()) return;
        traceWindowState("offscreen-recovery");
        // Extremely small work areas still need the whole window reachable.
        setMinimumSize(qMin(560, bounded.width()), qMin(360, bounded.height()));
        setGeometry(bounded);
        m_maximizeRestoreBounds = bounded;
    }

    void rememberRestoredGeometry() {
        if (isVisible() && m_everShown && !m_applyingVisibility &&
            !m_maximizePending && !m_applyingMaximize && !isMaximized() &&
            !isMinimized() && !isFullScreen()) {
            // Read the rectangle only after state/geometry notifications settle;
            // transient maximized dimensions must not replace normal bounds.
            m_saveGeometryTimer.start();
        }
    }

    void toggleMaximizedAnimated() {
        m_traceUntil = QDateTime::currentMSecsSinceEpoch() + 2500;
        traceWindowState("toggle-request");
        if (m_visibility.state() == QAbstractAnimation::Running)
            cancelVisibilityForUser();
        const QRect start = m_maximizeOverlay ? m_maximizeOverlay->frame() : geometry();
        if (m_maximizePending) {
            m_maximizeAnimation.stop();
            m_maximizeTarget = !m_maximizeTarget;
        } else {
            m_maximizeTarget = !isMaximized();
            // Only a settled normal window may replace the restore rectangle.
            if (!isMaximized()) {
                m_maximizeRestoreBounds = geometry();
                m_hasRestoreBounds = true;
                saveRestoredGeometry();
            } else if (!m_hasRestoreBounds || !m_maximizeRestoreBounds.isValid())
                // Use the current monitor, not the one used by hidden warm-up.
                m_maximizeRestoreBounds = BrowserResize::defaultRestoredBounds(screen()->availableGeometry());
        }
        m_maximizePending = true;
        traceWindowState("toggle-target");
        m_maximizeRestoreBounds = onScreenBounds(m_maximizeRestoreBounds);
        setProperty("browserMaximizeTarget", m_maximizeTarget);
        bool animate = isVisible() && motionEnabled();
#ifdef GODROLL_TEST_SETTINGS
        // Exercise the actual interrupted timeline without opening a window.
        animate = animate || property("testAnimateHiddenMaximize").toBool();
#endif
        if (!animate) {
            finishMaximizeTransition();
            return;
        }
        const QRect destination = m_maximizeTarget
            ? BrowserResize::maximizedBounds(screen()->availableGeometry()) : m_maximizeRestoreBounds;
        if (!m_maximizeOverlay) {
            const QPixmap snapshot = grab();
            if (snapshot.isNull()) {
                finishMaximizeTransition();
                return;
            }
            m_maximizeOverlay = std::make_unique<BrowserMaximizeOverlay>(this, snapshot,
                start.united(BrowserResize::maximizedBounds(screen()->availableGeometry()))
                     .united(m_maximizeRestoreBounds));
            m_maximizeOverlay->setFrame(start);
            m_maximizeOverlay->finishRequested = [this]() { finishMaximizeTransition(); };
            if (isVisible()) {
                m_maximizeOverlay->show();
                m_maximizeOverlay->raise();
                // Keep a nonzero native alpha: zero makes the real window
                // click-through on Windows and can leave input on another app.
                setWindowOpacity(1.0 / 255);
            }
        }
        {
            const QSignalBlocker blocker(&m_maximizeAnimation);
            m_maximizeAnimation.setStartValue(start);
            m_maximizeAnimation.setEndValue(destination);
        }
        m_maximizeAnimation.start();
        m_maximizeDeadline.start();
        updateResizeHandles();
    }

    void finishMaximizeTransition(bool keepMinimized = false) {
        traceWindowState("finish-request");
        if (!m_maximizePending || m_applyingMaximize) return;
        QScopedValueRollback<bool> guard(m_applyingMaximize, true);
        const bool wasVisible = isVisible();
        keepMinimized = keepMinimized || isMinimized();
        m_maximizeAnimation.stop();
        m_maximizeDeadline.stop();
        m_maximizeRestoreBounds = onScreenBounds(m_maximizeRestoreBounds);
        setMinimumSize(qMin(560, m_maximizeRestoreBounds.width()), qMin(360, m_maximizeRestoreBounds.height()));
        // Commit the real window state only once, after the snapshot transition.
        // There are no intermediate viewport sizes for Chromium to lay out.
        const Qt::WindowStates target = m_maximizeTarget ? Qt::WindowMaximized : Qt::WindowNoState;
#ifdef Q_OS_WIN
        if (m_customWindow && wasVisible && !keepMinimized && QGuiApplication::platformName() == "windows") {
            // Frameless Qt state can diverge from the HWND's maximize state.
            // Commit the native transition first; only then synchronize Qt and
            // apply normal geometry. Never show a hidden/minimized window here.
            const auto hwnd = reinterpret_cast<HWND>(winId());
            ShowWindow(hwnd, m_maximizeTarget ? SW_MAXIMIZE : SW_SHOWNOACTIVATE);
            traceWindowState("after-native-state");
        }
#endif
        setWindowState(target | (keepMinimized ? Qt::WindowMinimized : Qt::WindowNoState));
        traceWindowState("after-set-state");
        if (!m_maximizeTarget && geometry() != m_maximizeRestoreBounds)
            setGeometry(m_maximizeRestoreBounds);
        traceWindowState("after-set-geometry");
        if (wasVisible && !keepMinimized) show();
        m_restoreState = target;
        m_maximizePending = false;
        setProperty("browserMaximizeTarget", QVariant());
        updateWindowShape();
        updateResizeHandles();
        setWindowOpacity(1);
        if (m_maximizeOverlay) m_maximizeOverlay->hide();
        m_maximizeOverlay.reset();
        if (centralWidget() && centralWidget()->layout()) centralWidget()->layout()->activate();
        bool restoreConfirmed = !m_maximizeTarget && !keepMinimized && !isMaximized() &&
            !isMinimized() && geometry() == m_maximizeRestoreBounds;
#ifdef Q_OS_WIN
        if (restoreConfirmed && wasVisible && QGuiApplication::platformName() == "windows") {
            const auto hwnd = reinterpret_cast<HWND>(winId());
            RECT bounds{};
            restoreConfirmed = !IsZoomed(hwnd) && !IsIconic(hwnd) && GetWindowRect(hwnd, &bounds);
            if (restoreConfirmed && m_customWindow)
                restoreConfirmed = qAbs(bounds.right - bounds.left - qRound(width() * devicePixelRatioF())) <= 1 &&
                    qAbs(bounds.bottom - bounds.top - qRound(height() * devicePixelRatioF())) <= 1;
        }
#endif
        if (restoreConfirmed) {
            m_hasRestoreBounds = true;
            saveRestoredGeometry();
        }
        traceWindowState(restoreConfirmed ? "restore-confirmed" : "restore-not-confirmed");
        m_view->update();
        update();
        traceWindowState("finish-complete");
        QTimer::singleShot(0, this, [this]() { traceWindowState("after-event-loop"); });
        QTimer::singleShot(100, this, [this]() { traceWindowState("after-100ms"); });
        QTimer::singleShot(500, this, [this]() { traceWindowState("after-500ms"); });
    }

    void updateWindowShape() {
        if (!m_customWindow || isMaximized() || isFullScreen()) {
            if (!mask().isEmpty()) clearMask();
            return;
        }
        // Clip the actual native window, including the WebEngine surface.
        // A stylesheet radius alone does not clip child content or input.
        QPainterPath outline;
        outline.addRoundedRect(QRectF(rect()), 8, 8);
        const QRegion rounded(outline.toFillPolygon().toPolygon());
        if (mask() != rounded) setMask(rounded);
    }

    bool motionEnabled() const {
        if (!m_customWindow) return false;
#ifdef Q_OS_WIN
        BOOL enabled = TRUE;
        if (SystemParametersInfo(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0) && !enabled)
            return false;
#endif
        return style()->styleHint(QStyle::SH_Widget_Animate, nullptr, this);
    }

    void animateVisibility() {
        if (!motionEnabled()) { finishVisibility(); return; }
        {
            // Reconfiguring a stopped QVariantAnimation also emits valueChanged
            // at its old playhead. Do not let that overwrite our reversal point.
            const QSignalBlocker blocker(&m_visibility);
            m_visibility.setStartValue(m_progress);
            m_visibility.setEndValue(m_targetVisible ? 1.0 : 0.0);
            m_visibility.setDuration(qMax(1, qRound((m_targetVisible ? 150 : 110) *
                                                  (m_targetVisible ? 1 - m_progress : m_progress))));
            m_visibility.setEasingCurve(m_targetVisible ? QEasingCurve::OutCubic : QEasingCurve::InCubic);
        }
        m_visibility.start();
        updateResizeHandles();
    }

    void applyVisibilityFrame() {
        // Visibility shortcuts never resize, move, restore or maximize an
        // existing window. Native geometry changes also relayout Chromium.
        setWindowOpacity(m_progress);
    }

    void finishVisibility() {
        QScopedValueRollback<bool> guard(m_applyingVisibility, true);
        m_progress = m_targetVisible ? 1 : 0;
        if (!m_targetVisible) hide();
        setWindowOpacity(1);
        updateResizeHandles();
    }

    void cancelVisibilityForUser() {
        m_visibility.stop();
        m_targetVisible = isVisible();
        m_progress = 1;
        setWindowOpacity(1);
        updateResizeHandles();
    }

    void updateResizeHandles() {
        const int edge = BrowserResize::Edge, corner = BrowserResize::Corner;
        const QRect areas[] = {
            {0, corner, edge, qMax(0, height() - 2 * corner)},
            {width() - edge, corner, edge, qMax(0, height() - 2 * corner)},
            {corner, 0, qMax(0, width() - 2 * corner), edge},
            {corner, height() - edge, qMax(0, width() - 2 * corner), edge},
            {0, 0, corner, corner}, {width() - corner, 0, corner, corner},
            {0, height() - corner, corner, corner}, {width() - corner, height() - corner, corner, corner}
        };
        const bool enabled = m_customWindow && !isMaximized() && !isFullScreen() &&
            m_visibility.state() != QAbstractAnimation::Running && !m_maximizePending;
        for (int i = 0; i < m_resizeHandles.size(); ++i) {
            m_resizeHandles[i]->setGeometry(areas[i]);
            m_resizeHandles[i]->setVisible(enabled);
            m_resizeHandles[i]->raise();
        }
    }

    BrowserView *m_view;
    QStackedWidget *m_stack;
    const bool m_customWindow = customBrowserWindowEnabled();
    QList<ResizeHandle *> m_resizeHandles;
    QVariantAnimation m_visibility;
    QVariantAnimation m_maximizeAnimation;
    std::unique_ptr<BrowserMaximizeOverlay> m_maximizeOverlay;
    QTimer m_maximizeDeadline;
    QTimer m_saveGeometryTimer;
    qint64 m_traceUntil = 0;
    QRect m_maximizeRestoreBounds;
    QRect m_savedRestoreBounds;
    bool m_hasRestoreBounds = false;
    bool m_maximizePending = false;
    bool m_applyingMaximize = false;
    bool m_maximizeTarget = false;
    qreal m_progress = 0;
    bool m_targetVisible = false;
    Qt::WindowStates m_restoreState = Qt::WindowMaximized;
    bool m_everShown = false;
    bool m_applyingVisibility = false;
    QUrl m_requestedUrl;
    quint64 m_routerRequest = 0;
    bool m_routerPending = false;
    QElapsedTimer m_routerDeadline;
    bool m_loading = false;
    bool m_failed = false;
};

class BrowserSession final {
public:
    QWebEngineProfile *profile()
    {
        if (m_profile)
            return m_profile.get();
        // Lazy creation keeps Chromium initialization out of launcher boot.
        const QString storage = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
            + "/WebEngine";
        if (!QDir().mkpath(storage))
            return nullptr;
        m_profile = std::make_unique<QWebEngineProfile>("GodrollBrowser");
        m_profile->setPersistentStoragePath(storage + "/Profile");
        m_profile->setCachePath(storage + "/Cache");
        m_profile->setPersistentCookiesPolicy(QWebEngineProfile::ForcePersistentCookies);
        return m_profile.get();
    }

private:
    std::unique_ptr<QWebEngineProfile> m_profile;
};

class EmbeddedBrowserBackend final : public AppWindowBackend {
public:
    EmbeddedBrowserBackend(std::shared_ptr<BrowserSession> session, BrowserNavigationPolicy policy,
                           QString name = "godrollEmbeddedBrowser",
                           QString title = "Browser")
        : m_session(std::move(session)), m_policy(resolvedPolicy(std::move(policy))),
          m_name(std::move(name)), m_title(std::move(title)) {}

    bool ensureWindow() override
    {
        if (m_window)
            return true;
        auto *profile = m_session->profile();
        if (!profile)
            return false;
        m_window = std::make_unique<BrowserWindow>(profile, m_policy, m_name, m_title);
        return true;
    }
    QUrl currentUrl() const override { return m_window ? m_window->currentUrl() : QUrl(); }
    QUrl requestedUrl() const override { return m_window ? m_window->requestedUrl() : QUrl(); }
    bool isLoading() const override { return m_window && m_window->isLoading(); }
    bool isVisible() const override {
        return m_window && m_window->wantsVisible();
    }
    bool isForeground() const override {
        return isVisible() && QApplication::activeWindow() == m_window.get();
    }
    void closeWindow() override {
        if (m_window)
            m_window->close();
    }
    void navigate(const QUrl &url) override { m_window->navigate(url); }
    void showMaximizedAndActivate() override
    {
        m_window->reveal();
        m_window->raise();
        m_window->activateWindow();
        m_window->focusPage();
#ifdef Q_OS_WIN
        SetForegroundWindow(reinterpret_cast<HWND>(m_window->winId()));
#endif
    }

private:
    // Release our view before releasing the shared profile. Closing or
    // destroying either window must leave the other's session intact.
    std::shared_ptr<BrowserSession> m_session;
    BrowserNavigationPolicy m_policy;
    QString m_name;
    QString m_title;
    std::unique_ptr<BrowserWindow> m_window;
};
}

std::unique_ptr<AppWindowBackend> createEmbeddedBrowserBackend(BrowserNavigationPolicy policy)
{
    return std::make_unique<EmbeddedBrowserBackend>(std::make_shared<BrowserSession>(), std::move(policy));
}

EmbeddedBrowserBackends createEmbeddedBrowserBackends(BrowserNavigationPolicy policy)
{
    auto session = std::make_shared<BrowserSession>();
    return {
        std::make_unique<EmbeddedBrowserBackend>(session, policy, "godrollWeaponsBrowser", "Weapons"),
        std::make_unique<EmbeddedBrowserBackend>(session, policy, "godrollInventoryBrowser", "My Inventory")
    };
}

