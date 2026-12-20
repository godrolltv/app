#include "embeddedbrowserwindow.h"
#include "browsertitlebar.h"
#include "browsertabs.h"
#include "browserpagecolor.h"
#include "browsercolors.h"
#include "browserweaponidentity.h"
#include "browserresize.h"
#include "browserwindowpreferences.h"
#include "browsercontextmenu.h"
#include "browservisibilityoverlay.h"
#include "focustrace.h"
#include <QContextMenuEvent>
#include <QUrlQuery>

#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QDesktopServices>
#include <QIcon>
#include <QLabel>
#include <QMainWindow>
#include <QPushButton>
#include <QShortcut>
#include <QPainter>
#include <QImageReader>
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
#include <QUuid>
#include <QElapsedTimer>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <QWebEnginePage>
#include <QWebEngineLoadingInfo>
#include <QWebEngineProfile>
#include <QWebEngineSettings>
#include <QWebEngineView>
#include <QWebEngineHistory>
#include <QWebEngineScript>
#include <QWebEngineScriptCollection>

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

bool isInventoryUrl(const QUrl &url, const QUrl &origin) {
    const int defaultPort = origin.scheme() == "https" ? 443 : 80;
    return isExternalWebUrl(url) && url.scheme() == origin.scheme() && url.host() == origin.host() &&
        url.port(defaultPort) == origin.port(defaultPort) &&
        (url.path() == "/my-inventory" || url.path().startsWith("/my-inventory/"));
}

bool isInventoryHome(const QUrl &url) {
    QUrlQuery query(url);
    query.removeAllQueryItems("source");
    return (url.path() == "/my-inventory" || url.path() == "/my-inventory/") &&
        query.isEmpty() && !url.hasFragment();
}

BrowserNavigationPolicy resolvedPolicy(BrowserNavigationPolicy policy) {
    if (!policy.isInternal) policy.isInternal = isInternalBrowserUrl;
    if (!policy.openExternal) policy.openExternal = QDesktopServices::openUrl;
    if (!policy.routeExternalLinks) {
        const auto trustedOrigin = policy.isInternal;
        policy.isInternal = [trustedOrigin](const QUrl &url) {
            return isExternalWebUrl(url) || trustedOrigin(url);
        };
    }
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
    std::function<void(const QUrl &)> routeToTab;
    void configureTab(bool inventory) {
        m_inventoryTab = inventory;
        m_inventoryToken = QUuid::createUuid().toString(QUuid::WithoutBraces);
        QWebEngineScript guard;
        guard.setName("Godroll.tv dedicated inventory navigation");
        guard.setInjectionPoint(QWebEngineScript::DocumentCreation);
        guard.setWorldId(QWebEngineScript::MainWorld);
        guard.setRunsOnSubFrames(false);
        const QString args = QString::fromUtf8(QJsonDocument(QJsonArray{m_policy.inventoryOrigin.toString(), m_inventoryToken, inventory}).toJson(QJsonDocument::Compact));
        guard.setSourceCode(QStringLiteral(R"JS((() => {
            const [homeValue, token, inventory] = %1;
            const home = new URL(homeValue);
            const isInventory = url => url.origin === home.origin &&
                (url.pathname === '/my-inventory' || url.pathname.startsWith('/my-inventory/'));
            const allowed = url => isInventory(url) === inventory;
            const report = console.info.bind(console);
            const depart = url => report(token + ':' + url.href);
            // Next can render the destination even when Chromium cancels pushState.
            // Hand cross-tab routes off before the page router changes its state.
            if (location.origin === home.origin) {
                const installRouterGuard = () => {
                    const router = window.next?.router;
                    if (!router) return false;
                    for (const method of ['push', 'replace']) {
                        const original = router[method];
                        if (typeof original !== 'function') continue;
                        router[method] = function(...args) {
                            const target = args[1] || args[0];
                            if (typeof target === 'string' && URL.canParse(target, location.href)) {
                                const url = new URL(target, location.href);
                                if (url.origin === home.origin && !allowed(url)) {
                                    depart(url);
                                    return Promise.resolve(false);
                                }
                            }
                            return original.apply(this, args);
                        };
                    }
                    return true;
                };
                document.addEventListener('DOMContentLoaded', () => {
                    if (!installRouterGuard()) window.addEventListener('load', installRouterGuard, {once:true});
                }, {once:true});
            }
            document.addEventListener('click', event => {
                if (event.defaultPrevented || event.button !== 0) return;
                const link = event.composedPath().find(node => node instanceof HTMLAnchorElement);
                if (!link || link.hasAttribute('download')) return;
                const url = new URL(link.href, location.href);
                if (!/^https?:$/.test(url.protocol) || allowed(url)) return;
                event.preventDefault();
                event.stopImmediatePropagation();
                depart(url);
            }, true);
            if (window.navigation) navigation.addEventListener('navigate', event => {
                const url = new URL(event.destination.url);
                if (!event.cancelable || allowed(url) || !/^https?:$/.test(url.protocol)) return;
                event.preventDefault();
                depart(url);
            });
        })();)JS").arg(args));
        scripts().insert(guard);
    }

protected:
    bool acceptNavigationRequest(const QUrl &url, NavigationType type, bool isMainFrame) override
    {
        // Subframes and network resources are not user page navigation.
        if (!isMainFrame) return true;
        if (shouldRouteToTab(url)) {
            m_rejectedNavigation = true;
            routeToTab(url);
            return false;
        }
        if (type == NavigationTypeBackForward && url == QUrl("about:blank") && m_hasWebNavigation) {
            m_rejectedNavigation = true;
            return false;
        }
        if (isExternalWebUrl(url)) m_hasWebNavigation = true;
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
    bool shouldRouteToTab(const QUrl &url) const {
        // A transient popup receiver has no assigned tab, so forward either destination.
        return routeToTab && isExternalWebUrl(url) &&
            (m_inventoryToken.isEmpty() || isInventoryUrl(url, m_policy.inventoryOrigin) != m_inventoryTab);
    }
    void javaScriptConsoleMessage(JavaScriptConsoleMessageLevel level, const QString &message,
                                 int line, const QString &source) override {
        const QString prefix = m_inventoryToken + ':';
        if (!m_inventoryToken.isEmpty() && message.startsWith(prefix)) {
            const QUrl destination(message.mid(prefix.size()));
            if (shouldRouteToTab(destination)) routeToTab(destination);
            return;
        }
        QWebEnginePage::javaScriptConsoleMessage(level, message, line, source);
    }
    bool m_inventoryTab = false;
    QString m_inventoryToken;
    BrowserNavigationPolicy m_policy;
    bool m_rejectedNavigation = false;
    bool m_hasWebNavigation = false;
};

class BrowserView final : public QWebEngineView {
public:
    BrowserView(QWebEngineProfile *profile, BrowserNavigationPolicy policy, QWidget *parent = nullptr)
        : QWebEngineView(parent), m_policy(std::move(policy))
    {
        auto *browserPage = new BrowserPage(profile, m_policy, this);
        setPage(browserPage);
        QWebEngineScript nativeMarker;
        nativeMarker.setName("Godroll.tv native browser marker");
        nativeMarker.setInjectionPoint(QWebEngineScript::DocumentCreation);
        nativeMarker.setWorldId(QWebEngineScript::MainWorld);
        nativeMarker.setRunsOnSubFrames(false);
        nativeMarker.setSourceCode("if (location.origin === 'https://godroll.tv') Object.defineProperty(window, '__godrollNativeBrowser', {value: true});");
        page()->scripts().insert(nativeMarker);
        browserPage->onExternalNavigation = [this]() {
            if (isWindow() && parentWidget()) deleteLater();
        };
        page()->setBackgroundColor(browserThemeBackground().color());
        connect(this, &QWebEngineView::loadFinished, this, [this](bool ok) {
            if (!m_initialHistoryCleared && ok && isExternalWebUrl(url())) {
                history()->clear(); // Drop warm-up entries, retain the current page.
                m_initialHistoryCleared = true;
            }
        });
        settings()->setAttribute(QWebEngineSettings::LocalContentCanAccessFileUrls, false);
        settings()->setAttribute(QWebEngineSettings::LocalContentCanAccessRemoteUrls, false);
        connect(page(), &QWebEnginePage::windowCloseRequested, this, [this]() {
            if (onCloseRequested) onCloseRequested(); else window()->close();
        });
    }
    std::function<void()> onCloseRequested;
    std::function<void(const QUrl &)> onNewTabRequested;

protected:
    void contextMenuEvent(QContextMenuEvent *event) override {
        auto *menu = createStandardContextMenu();
        if (!menu) return;
        menu->setParent(this, menu->windowFlags());
        configureBrowserContextMenu(menu, [this]() { return url(); },
                                    [](const QUrl &url) { return QDesktopServices::openUrl(url); }, page());
        connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
        menu->popup(event->globalPos());
        event->accept();
    }

    QWebEngineView *createWindow(QWebEnginePage::WebWindowType) override
    {
        if (onNewTabRequested) {
            auto *receiver = new BrowserView(page()->profile(), m_policy, this);
            const auto openTab = onNewTabRequested;
            static_cast<BrowserPage *>(receiver->page())->routeToTab =
                [receiver, openTab](const QUrl &url) {
                    openTab(url);
                    receiver->deleteLater();
                };
            return receiver;
        }
        // Popups use the same resolved policy as redirects and normal links.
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
    bool m_initialHistoryCleared = false;
};

class BrowserLoadingSpinner final : public QWidget {
public:
    explicit BrowserLoadingSpinner(QWidget *parent) : QWidget(parent) {
        // Web Loading.js: 64 px logo, with room for its rotated 1.1x bounds.
        setFixedSize(104, 104);
        setAccessibleName("Loading page");
        QImageReader logo(":/qt/qml/GodrollLauncher/resources/logo.svg");
        logo.setScaledSize(QSize(256, 256));
        m_logo = logo.read();
        m_easing.setType(QEasingCurve::BezierSpline);
        m_easing.addCubicBezierSegment(QPointF(0.4, 0), QPointF(0.2, 1), QPointF(1, 1));
        m_animation.setStartValue(0.0);
        m_animation.setEndValue(1.0);
        m_animation.setDuration(3000);
        m_animation.setLoopCount(-1);
        connect(&m_animation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
            m_phase = value.toReal();
            update();
        });
    }
protected:
    void showEvent(QShowEvent *event) override {
        QWidget::showEvent(event);
        bool animate = true;
#ifdef Q_OS_WIN
        BOOL enabled = TRUE;
        if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0)) animate = enabled;
#endif
        if (animate) m_animation.start();
        else { m_phase = 0; update(); }
    }
    void hideEvent(QHideEvent *event) override {
        m_animation.stop();
        QWidget::hideEvent(event);
    }
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        // CSS applies the cubic-bezier independently between each keyframe.
        const qreal position = m_phase * 4;
        const int segment = qMin(3, int(position));
        const qreal eased = m_easing.valueForProgress(position - segment);
        const qreal pulse = segment % 2 == 0 ? eased : 1 - eased;
        painter.translate(rect().center() + QPointF(0.5, 0.5));
        painter.rotate((segment + eased) * 90);
        painter.scale(1 + 0.1 * pulse, 1 + 0.1 * pulse);
        painter.setOpacity(1 - 0.1 * pulse);
        painter.drawImage(QRectF(-32, -32, 64, 64), m_logo);
    }
private:
    QVariantAnimation m_animation;
    QImage m_logo;
    QEasingCurve m_easing;
    qreal m_phase = 0;
};

class BrowserWindow final : public QMainWindow {
public:
    std::function<void()> onNewWeaponTab;
    std::function<void()> onVisibilityChanged;
    BrowserWindow(QWebEngineProfile *profile, BrowserNavigationPolicy policy, const QString &name, const QString &title, bool tabs = false)
        : QMainWindow(nullptr, (customBrowserWindowEnabled() || browserHeaderHidden() ? Qt::Tool : Qt::Window)
                                  | Qt::WindowMinMaxButtonsHint | Qt::WindowCloseButtonHint),
          m_view(new BrowserView(profile, policy, this)), m_stack(new QStackedWidget(this)),
          m_tabMode(tabs), m_profile(profile), m_navigationPolicy(std::move(policy))
    {
        if (m_frameless) setWindowFlag(Qt::FramelessWindowHint);
        if (m_customWindow) setAttribute(Qt::WA_TranslucentBackground);
        setMinimumSize(500, 500);
        setObjectName(name);
        setWindowTitle(title);
        connect(m_view, &QWebEngineView::titleChanged, this, [this](const QString &title) {
            if (!m_tabMode) setWindowTitle(title);
        });
        setWindowIcon(QApplication::windowIcon());
        resize(1280, 800);
        m_stack->addWidget(m_view);

        m_loadingPage = new QWidget(m_stack);
        m_loadingPage->setObjectName("browserInitialLoading");
        auto *loadingLayout = new QVBoxLayout(m_loadingPage);
        loadingLayout->setAlignment(Qt::AlignCenter);
        loadingLayout->addWidget(new BrowserLoadingSpinner(m_loadingPage), 0, Qt::AlignCenter);
        m_stack->addWidget(m_loadingPage);

        auto *error = new QWidget(m_stack);
        m_errorPage = error;
        auto *layout = new QVBoxLayout(error);
        layout->setAlignment(Qt::AlignCenter);
        layout->setSpacing(16);
        auto *message = new QLabel("Godroll.tv couldn't load. Check your connection and try again.", error);
        m_errorMessage = message;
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
        m_titleBar = titleBar;
        titleBar->setCloseButtonVisible(!m_tabMode || (m_customWindow && !m_headerHidden));
        if (m_tabMode) titleBar->setCloseHandler([this]() { closeAllTabs(); }, "Close all tabs");
        titleBar->setMaximizeHandler([this]() { toggleMaximizedAnimated(); });
        titleBar->setBeforeMoveHandler([this]() {
            finishMaximizeTransition();
            if (m_marginMaximized) applyMaximizedState(false, false);
        });
        contentLayout->addWidget(titleBar);
        titleBar->setVisible(m_customWindow && !m_headerHidden);
        connect(m_view, &QWebEngineView::titleChanged, titleBar, [this, titleBar](const QString &pageTitle) {
            if (!m_tabMode && !m_loading) titleBar->setPageTitle(pageTitle);
        });
        auto *origin = new QLabel(container);
        m_originLabel = origin;
        origin->setObjectName("browserOrigin");
        origin->setTextFormat(Qt::PlainText);
        origin->setStyleSheet("background: #252525; color: white; padding: 10px 16px; font-family: 'Space Grotesk';");
        origin->hide();
        contentLayout->addWidget(origin);
        if (m_tabMode) {
            auto *strip = new QWidget(container);
            m_tabStrip = strip;
            strip->setObjectName("browserTabStrip");
            strip->setStyleSheet("#browserTabStrip { background: #1a1a1a; }");
            auto *row = new QHBoxLayout(strip);
            row->setContentsMargins(0, 0, 0, 0);
            row->setSpacing(0);
            m_tabBar = new BrowserTabs(strip);
            m_tabBar->setFocusPolicy(Qt::NoFocus);
            m_tabBar->contextMenuRequested = [this](int index, const QPoint &position) {
                showTabContextMenu(index, position);
            };
            m_tabBar->surfaceChanged = [this]() { updateWindowShape(); };
            row->addWidget(m_tabBar, 1);
            row->addSpacing(16); // Never let the final tab touch Close all.
            auto *closeAll = createBrowserCloseAllButton(strip);
            closeAll->setVisible(!m_customWindow || m_headerHidden);
            auto *closeColumn = new QVBoxLayout;
            // Tabs are painted with a 3 px top inset; align to their visible body.
            closeColumn->setContentsMargins(0, 3, 0, 0);
            closeColumn->setSpacing(0);
            closeColumn->addStretch();
            closeColumn->addWidget(closeAll);
            closeColumn->addStretch();
            row->addLayout(closeColumn);
            connect(closeAll, &QAbstractButton::clicked, this, [this]() { closeAllTabs(); });
            auto *closeWeapons = new QShortcut(QKeySequence("Ctrl+Shift+W"), this);
            auto *newWeaponTab = new QShortcut(QKeySequence("Ctrl+T"), this);
            newWeaponTab->setObjectName("browserNewWeaponTab");
            newWeaponTab->setAutoRepeat(false);
            connect(newWeaponTab, &QShortcut::activated, this, [this]() {
                if (onNewWeaponTab) onNewWeaponTab();
            });
            closeWeapons->setObjectName("browserCloseWeaponTabs");
            closeWeapons->setAutoRepeat(false);
            connect(closeWeapons, &QShortcut::activated, this, [this]() {
                for (int index = int(m_tabs.size()) - 1; index >= 0; --index)
                    if (!m_tabs[index]->property("inventoryTab").toBool()) closeTab(index);
            });
            connect(m_tabBar, &QTabBar::currentChanged, this, [this](int index) { selectTab(index); });
            connect(m_tabBar, &QTabBar::tabMoved, this, [this](int from, int to) {
                m_tabs.move(from, to);
                for (int i = 1; i < m_tabs.size(); ++i) {
                    if (m_tabs[i]->property("inventoryTab").toBool()) {
                        m_tabBar->moveTab(i, 0);
                        break;
                    }
                }
                selectTab(m_tabBar->currentIndex());
            });
            for (int index = 0; index < 10; ++index) {
                auto *shortcut = new QShortcut(QKeySequence(QString("Ctrl+%1").arg((index + 1) % 10)), this);
                shortcut->setObjectName(QString("browserSelectTab%1").arg(index + 1));
                shortcut->setAutoRepeat(false);
                connect(shortcut, &QShortcut::activated, this, [this, index]() {
                    if (index < m_tabs.size()) m_tabBar->setCurrentIndex(index);
                });
            }
            contentLayout->addWidget(strip);
            wireTabView(m_view);
        }
        {
            auto *pageColorPoll = new QTimer(this);
            pageColorPoll->setInterval(750);
            connect(pageColorPoll, &QTimer::timeout, this, [this]() {
                if (isVisible() && !m_loading) refreshPageColor(m_view);
            });
            pageColorPoll->start();
        }
        contentLayout->addWidget(m_stack, 1);
        setCentralWidget(container);
        container->installEventFilter(this);
        applyThemeBackground();
        if (m_headerHidden && !m_tabMode) m_headerlessClose = createBrowserCloseButton(this);
        auto *escapePoll = new QTimer(this);
        escapePoll->setInterval(150);
        connect(escapePoll, &QTimer::timeout, this, [this]() {
            if (m_escapePollPending || !hasNativeFocus() || m_loading) return;
            const auto url = m_view->url();
            if (url.scheme() != "https" || url.host() != "godroll.tv" || url.port(443) != 443) return;
            m_escapePollPending = true;
            const auto generation = m_escapeGeneration;
            const QPointer<BrowserWindow> guard(this);
            m_view->page()->runJavaScript(QStringLiteral(R"JS((() => {
                const bridge = window.__godrollLauncherEscape;
                if (bridge?.version !== 1) return null;
                const state = bridge.state();
                return {...state, close: bridge.consumeCloseRequest()};
            })())JS"), [guard, generation, url](const QVariant &result) {
                if (!guard) return;
                guard->m_escapePollPending = false;
                if (generation != guard->m_escapeGeneration || url != guard->m_view->url()) return;
                const auto state = result.toMap();
                if (state.value("close").toBool())
                    writeFocusTrace("browser.escape-request", {{"window", guard->objectName()},
                        {"nativeFocus", guard->hasNativeFocus()}, {"loading", guard->m_loading},
                        {"generation", qint64(generation)}, {"inputFocused", state.value("inputFocused").toBool()},
                        {"safeToClose", state.value("safeToClose").toBool()}});
                const bool known = state.value("version").toInt() == 1;
                guard->setProperty("browserEscapeStateKnown", known);
                guard->setProperty("browserInputFocused", known && state.value("inputFocused").toBool());
                guard->setProperty("browserEscapeSafe", known && state.value("safeToClose").toBool());
                if (known && state.value("close").toBool() && !guard->m_loading && guard->hasNativeFocus())
                    guard->hideFromController();
            });
        });
        escapePoll->start();
        if (m_frameless) {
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
        m_maximizeAnimation.setDuration(220);
        m_maximizeAnimation.setEasingCurve(QEasingCurve::OutCubic);
        connect(&m_maximizeAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
            if (m_maximizePending && !m_applyingMaximize) {
                QScopedValueRollback<bool> guard(m_applyingMaximize, true);
                setGeometry(value.toRect());
            }
        });
        connect(&m_maximizeAnimation, &QVariantAnimation::finished, this, [this]() { finishMaximizeTransition(); });
        m_maximizeDeadline.setObjectName("browserMaximizeDeadline");
        m_maximizeDeadline.setParent(this);
        m_maximizeDeadline.setSingleShot(true);
        m_maximizeDeadline.setInterval(450);
        connect(&m_maximizeDeadline, &QTimer::timeout, this, [this]() { finishMaximizeTransition(); });
        connect(m_view, &QWebEngineView::urlChanged, origin, [this, origin](const QUrl &url) {
            if (m_tabMode) return;
            const bool trusted = url.scheme() == "https" && url.host() == "godroll.tv" &&
                                 url.port(443) == 443 && url.userInfo().isEmpty();
            origin->setVisible(!trusted && url != QUrl("about:blank") && !url.isEmpty());
            origin->setText("Browsing: " + url.toString(QUrl::RemoveUserInfo | QUrl::RemovePath |
                                                        QUrl::RemoveQuery | QUrl::RemoveFragment));
        });
        connect(m_view->page(), &QWebEnginePage::loadingChanged, this,
                [this, error, titleBar](const QWebEngineLoadingInfo &info) {
            if (m_tabMode) return;
            switch (info.status()) {
            case QWebEngineLoadingInfo::LoadStartedStatus:
                ++m_escapeGeneration;
                setProperty("browserEscapeStateKnown", false);
                setProperty("browserEscapeSafe", false);
                m_routerPending = false;
                m_loading = true;
                titleBar->setPageTitle({});
                m_requestedUrl = info.url();
                m_stack->setCurrentWidget(!m_view->property("tabHasDocument").toBool() &&
                    info.url().scheme().startsWith("http") ? m_loadingPage : m_view);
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
                if (info.url() == m_requestedUrl) {
                    m_loading = false;
                    if (m_stack->currentWidget() == m_loadingPage) {
                        m_errorMessage->setText("Loading stopped. Reload to try again.");
                        m_stack->setCurrentWidget(error);
                    }
                }
                break;
            case QWebEngineLoadingInfo::LoadSucceededStatus:
                if (info.url().scheme().startsWith("http"))
                    m_view->setProperty("tabHasDocument", true);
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
                m_errorMessage->setText("Godroll.tv couldn't load. Check your connection and try again.");
                m_stack->setCurrentWidget(error);
                break;
            }
        });
        connect(m_view->page(), &QWebEnginePage::renderProcessTerminated, this,
                [this, error](QWebEnginePage::RenderProcessTerminationStatus status, int exitCode) {
            if (m_tabMode) return;
            writeFocusTrace("browser.renderer-exited", {{"status", int(status)}, {"exitCode", exitCode}, {"tabbed", false}});
            m_routerPending = false;
            m_loading = false;
            m_failed = true;
            m_stack->setCurrentWidget(error);
        });
        auto *closeShortcut = new QShortcut(QKeySequence("Ctrl+W"), this);
        closeShortcut->setAutoRepeat(false);
        connect(closeShortcut, &QShortcut::activated, this, [this]() {
            if (!m_tabMode) { this->close(); return; }
            const int index = m_tabBar->currentIndex();
            if (index >= 0 && index < m_tabs.size() && m_stickyInventory &&
                m_tabs[index]->property("inventoryTab").toBool()) {
                hideFromController();
                return;
            }
            closeTab(index);
        });
        auto *reloadShortcut = new QShortcut(this);
        reloadShortcut->setObjectName("browserReload");
        reloadShortcut->setKeys({QKeySequence(Qt::Key_F5), QKeySequence("Ctrl+R")});
        reloadShortcut->setAutoRepeat(false);
        connect(reloadShortcut, &QShortcut::activated, this, [this]() { m_view->reload(); });
        auto *hardReloadShortcut = new QShortcut(this);
        hardReloadShortcut->setObjectName("browserHardReload");
        // Qt maps Ctrl to Command on macOS; Meta also supports Command keys
        // presented as Meta by keyboards on Windows.
        hardReloadShortcut->setKeys({QKeySequence("Ctrl+Shift+R"), QKeySequence("Meta+Shift+R"),
                                     QKeySequence("Ctrl+F5"), QKeySequence("Shift+F5"),
                                     QKeySequence("Shift+R")});
        hardReloadShortcut->setAutoRepeat(false);
        connect(hardReloadShortcut, &QShortcut::activated, this, [this]() {
            m_view->page()->triggerAction(QWebEnginePage::ReloadAndBypassCache);
        });
        m_saveGeometryTimer.setParent(this);
        m_saveGeometryTimer.setSingleShot(true);
        m_saveGeometryTimer.setInterval(250);
        connect(&m_saveGeometryTimer, &QTimer::timeout, this, [this]() {
            if (!isVisible() || isBrowserMaximized() || isMinimized() || isFullScreen() ||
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
            : BrowserResize::defaultRestoredBounds(screen()->geometry());
        {
            QScopedValueRollback<bool> guard(m_applyingMaximize, true);
            setMinimumSize(500, 500);
            setGeometry(m_maximizeRestoreBounds);
        }
    }

    ~BrowserWindow() override {
        clearVisibilityOverlay();
        flushVisibilityTrace("window.destroyed");
        saveRestoredGeometry();
    }

    bool inventoryTabActive() const {
        return m_tabMode && m_tabs.contains(m_view) && m_view->property("inventoryTab").toBool();
    }
    QList<QPair<QUrl, bool>> tabDestinations() const {
        QList<QPair<QUrl, bool>> result;
        for (auto *view : m_tabs)
            result.append({view->property("tabRequestedUrl").toUrl(), view->property("inventoryTab").toBool()});
        return result;
    }
    int activeTabIndex() const { return m_tabBar ? m_tabBar->currentIndex() : -1; }
    void activateTabIndex(int index) { if (m_tabBar) m_tabBar->setCurrentIndex(index); }

    bool hasInventoryTab() const {
        for (auto *view : m_tabs)
            if (view->property("inventoryTab").toBool()) return true;
        return false;
    }
    void openTab(const QUrl &url, bool inventory, bool forceNew = false) {
        // A new open request must not inherit tabs explicitly closed during
        // the preceding exit, or be deleted by that exit's delayed cleanup.
        if (m_discardTabsAfterHide) {
            m_visibility.stop();
            m_targetVisible = false;
            finishVisibility();
        }
        if (!m_tabMode) { navigate(url); return; }
        inventory = isInventoryUrl(url, m_navigationPolicy.inventoryOrigin);
        const QString weaponIdentity = inventory ? QString() : browserWeaponIdentity(url);
        if (!forceNew && !weaponIdentity.isEmpty()) {
            for (int i = 0; i < m_tabs.size(); ++i) {
                if (!m_tabs[i]->property("inventoryTab").toBool() &&
                    m_tabs[i]->property("weaponIdentity").toString() == weaponIdentity) {
                    m_tabBar->setCurrentIndex(i);
                    selectTab(i);
                    // An explicit action route must not be swallowed by hash
                    // deduplication. Ordinary opens still preserve the roll.
                    if (url.path().endsWith("/godroll")) navigate(url);
                    return; // Ordinary opens keep the roll, state and in-flight load.
                }
            }
        }
        if (inventory) {
            for (int i = 0; i < m_tabs.size(); ++i) {
                if (m_tabs[i]->property("inventoryTab").toBool()) {
                    m_tabBar->setCurrentIndex(i);
                    selectTab(i);
                    // A plain open preserves filters; an explicit weapon or query replaces them.
                    const QUrl current = m_view->property("tabRequestedUrl").toUrl();
                    if (m_view->property("tabFailed").toBool() || m_view->property("tabStopped").toBool() ||
                        !isInventoryUrl(current, m_navigationPolicy.inventoryOrigin) ||
                        (!isInventoryHome(url) && current != url)) navigate(url);
                    return;
                }
            }
        }
        BrowserView *view = m_tabs.isEmpty() ? m_view : new BrowserView(m_profile, m_navigationPolicy, this);
        if (!m_tabs.isEmpty()) { m_stack->addWidget(view); wireTabView(view); }
        view->setProperty("inventoryTab", inventory);
        auto *page = static_cast<BrowserPage *>(view->page());
        page->configureTab(inventory);
        const QPointer<BrowserView> source(view);
        const auto route = [this, source](const QUrl &destination, bool newWindow) {
            QTimer::singleShot(0, this, [this, source, destination, newWindow]() {
                if (!source || !m_tabs.contains(source) || m_discardTabsAfterHide) return;
                openTab(destination, false);
                if (!newWindow && inventoryTabActive() && source != m_view && isInventoryHome(destination))
                    closeTab(m_tabs.indexOf(source));
            });
        };
        page->routeToTab = [route](const QUrl &url) { route(url, false); };
        view->onNewTabRequested = [route](const QUrl &url) { route(url, true); };
        view->setProperty("weaponIdentity", weaponIdentity);
        view->setProperty("tabRequestedUrl", url);
        view->setProperty("tabLoading", true);
        view->setProperty("tabFailed", false);
        const int index = inventory ? 0 : m_tabs.size();
        m_tabs.insert(index, view);
        {
            const QSignalBlocker blocker(m_tabBar);
            m_tabBar->insertTab(index, QString());
            m_tabBar->setTabData(index, inventory);
            const QPointer<BrowserView> guard(view);
            m_tabBar->addCloseButton(index, [this, guard]() { if (guard) closeTab(m_tabs.indexOf(guard)); });
            m_tabBar->setTabClosable(index, !inventory || !m_stickyInventory);
            m_tabBar->setCurrentIndex(index);
        }
        m_tabBar->setTabLoading(index, true);
        selectTab(index);
        view->setUrl(url);
    }

    void selectTab(int index) {
        m_tabBar->animateSelection();
        if (index < 0 || index >= m_tabs.size()) return;
        ++m_escapeGeneration;
        ++m_routerRequest;
        m_routerPending = false;
        m_view = m_tabs[index];
        syncActiveTab();
        if (onVisibilityChanged) onVisibilityChanged();
        if (hasNativeFocus()) focusPage();
    }
    void showTabContextMenu(int index, const QPoint &position) {
        if (index < 0 || index >= m_tabs.size()) return;
        const QPointer<BrowserView> target = m_tabs[index];
        auto *menu = new QMenu(this);
        for (auto action : {QWebEnginePage::Back, QWebEnginePage::Forward,
                            QWebEnginePage::Stop, QWebEnginePage::Reload})
            menu->addAction(target->page()->action(action));
        configureBrowserContextMenu(menu, [target]() { return target ? target->url() : QUrl(); },
                                    m_navigationPolicy.openExternal, target->page());
        menu->setObjectName("browserTabContextMenu");
        menu->addSeparator();
        auto *close = menu->addAction(browserMenuIcon("x"), "Close Tab");
        close->setObjectName("closeContextTab");
        close->setEnabled(!target->property("inventoryTab").toBool() || !m_stickyInventory);
        connect(close, &QAction::triggered, menu, [this, target]() {
            if (target) closeTab(m_tabs.indexOf(target));
        });
        const auto addBulkClose = [this, menu, target](const QString &text, const QString &name, bool rightOnly) {
            auto *action = menu->addAction(text);
            action->setObjectName(name);
            const int targetIndex = m_tabs.indexOf(target);
            bool available = false;
            for (int i = 0; i < m_tabs.size(); ++i)
                if (m_tabs[i] != target && !m_tabs[i]->property("inventoryTab").toBool() &&
                    (!rightOnly || i > targetIndex)) available = true;
            action->setEnabled(available);
            connect(action, &QAction::triggered, menu, [this, target, rightOnly]() {
                if (!target) return;
                const int targetIndex = m_tabs.indexOf(target);
                if (targetIndex < 0) return;
                // Resolve the target by view identity, not a captured tab index:
                // tabs can be reordered or removed while a menu is open.
                for (int i = int(m_tabs.size()) - 1; i >= 0; --i)
                    if (m_tabs[i] != target && !m_tabs[i]->property("inventoryTab").toBool() &&
                        (!rightOnly || i > targetIndex)) closeTab(i);
            });
        };
        addBulkClose("Close Other Tabs", "closeOtherContextTabs", false);
        addBulkClose("Close Tabs to the Right", "closeRightContextTabs", true);
        if (target->property("inventoryTab").toBool()) {
            menu->addSeparator();
            auto *sticky = menu->addAction(browserMenuIcon(m_stickyInventory ? "pin-off" : "pin"),
                                           m_stickyInventory ? "Unpin" : "Pin");
            sticky->setIconVisibleInMenu(true);
            sticky->setObjectName("stickyInventoryTab");
            connect(sticky, &QAction::triggered, menu, [this, target, close]() {
                const bool enabled = !m_stickyInventory;
                m_stickyInventory = enabled;
                LauncherSettings settings;
                settings.setValue("stickyInventoryTab", enabled);
                if (target) {
                    m_tabBar->setTabClosable(m_tabs.indexOf(target), !enabled);
                    close->setEnabled(!enabled);
                }
            });
        }
        connect(target, &QObject::destroyed, menu, &QMenu::close);
        connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
        menu->popup(position);
    }

    void closeTab(int index) {
        if (index < 0 || index >= m_tabs.size()) return;
        if (m_stickyInventory && m_tabs[index]->property("inventoryTab").toBool()) return;
        if (m_discardTabsAfterHide) return;
        if (m_tabs.size() == 1 && isVisible()) {
            closeAllTabs();
            return;
        }
        auto *removed = m_tabs[index];
        const bool active = removed == m_view;
        {
            const QSignalBlocker blocker(m_tabBar);
            m_tabs.removeAt(index);
            m_tabBar->removeTab(index);
            if (!m_tabs.isEmpty()) {
                const int next = active ? qMin(index, int(m_tabs.size()) - 1) : int(m_tabs.indexOf(m_view));
                m_tabBar->setCurrentIndex(next);
            }
        }
        m_stack->removeWidget(removed);
        removed->stop();
        removed->deleteLater();
        if (m_tabs.isEmpty()) {
            ++m_escapeGeneration;
            m_view = new BrowserView(m_profile, m_navigationPolicy, this);
            m_stack->addWidget(m_view);
            wireTabView(m_view);
            m_requestedUrl = {};
            m_loading = m_failed = false;
            m_stack->setCurrentWidget(m_view);
            setProperty("launcherPreviewDismissed", true);
            hideFromController();
        } else selectTab(m_tabBar->currentIndex());
    }
    void closeAllTabs() {
        if (m_discardTabsAfterHide) return;
        if (!m_tabs.isEmpty() && isVisible()) {
            // Capture and animate the intact page and tab strip. Destruction
            // only happens once the native browser window is hidden.
            m_discardTabsAfterHide = true;
            setProperty("launcherPreviewDismissed", !(m_stickyInventory && hasInventoryTab()));
            hideFromController();
            return;
        }
        for (int i = int(m_tabs.size()) - 1; i >= 0; --i) closeTab(i);
    }

    void discardClosedTabsAfterHide() {
        if (!m_discardTabsAfterHide || isVisible()) return;
        m_discardTabsAfterHide = false;
        recordVisibilityTrace("tabs.discard-after-hide");
        for (int i = int(m_tabs.size()) - 1; i >= 0; --i) closeTab(i);
    }

    void syncActiveTab() {
        const bool wasShowingPage = m_stack->currentWidget() == m_view;
        m_requestedUrl = m_view->property("tabRequestedUrl").toUrl();
        m_loading = m_view->property("tabLoading").toBool();
        m_failed = m_view->property("tabFailed").toBool();
        const bool firstDocument = !m_view->property("tabHasDocument").toBool();
        const bool stopped = m_view->property("tabStopped").toBool();
        m_errorMessage->setText(stopped ? "Loading stopped. Reload to try again."
            : "Godroll.tv couldn't load. Check your connection and try again.");
        m_stack->setCurrentWidget(m_failed || (firstDocument && stopped) ? m_errorPage
            : firstDocument && m_loading ? m_loadingPage : m_view);
        if (!wasShowingPage && m_stack->currentWidget() == m_view && hasNativeFocus())
            focusPage();
        const QString title = m_view->title();
        setWindowTitle(title.isEmpty() ? "Godroll.tv" : title);
        m_titleBar->setPageTitle(windowTitle());
        const auto url = m_view->url();
        const bool external = !isGodrollOrigin(url) && !url.isEmpty() && url != QUrl("about:blank");
        m_originLabel->setVisible(external);
        m_originLabel->setText("Browsing: " + url.toString(QUrl::RemoveUserInfo | QUrl::RemovePath | QUrl::RemoveQuery | QUrl::RemoveFragment));
        refreshPageColor(m_view);
    }
    void refreshPageColor(BrowserView *view) {
        const int index = m_tabs.indexOf(view);
        if (m_tabMode && index < 0) return;
        const QUrl url = view->url();
        if (!canReadBrowserPageColor(url) || view->property("tabLoading").toBool() || view->property("tabFailed").toBool()) {
            if (m_tabBar) m_tabBar->setPageBackground(index, {});
            return;
        }
        if (view->property("pageColorPending").toBool()) return;
        view->setProperty("pageColorPending", true);
        const int generation = view->property("pageColorGeneration").toInt();
        const QPointer<BrowserWindow> owner(this);
        const QPointer<BrowserView> pageView(view);
        view->page()->runJavaScript(browserThemeAndPageColorScript(), [owner, pageView, url, generation](const QVariant &result) {
            if (!owner || !pageView) return;
            pageView->setProperty("pageColorPending", false);
            if (pageView->url() != url || !canReadBrowserPageColor(pageView->url()) ||
                pageView->property("tabLoading").toBool() || generation != pageView->property("pageColorGeneration").toInt()) return;
            const int tab = owner->m_tabs.indexOf(pageView);
            const auto colors = result.toMap();
            if (owner->isVisible() && owner->m_view == pageView && !owner->m_loading && !owner->m_failed &&
                browserThemeBackground().remember(browserPageColorResult(colors.value("theme")))) {
                for (auto *widget : QApplication::topLevelWidgets())
                    if (auto *window = dynamic_cast<BrowserWindow *>(widget)) window->applyThemeBackground();
            }
            if (tab >= 0) owner->m_tabBar->setPageBackground(tab, browserPageColorResult(colors.value("page")));
        });
    }
    void wireTabView(BrowserView *view) {
        connect(view->page()->action(QWebEnginePage::Stop), &QAction::triggered, this, [this, view]() {
            view->setProperty("tabStopped", true);
            view->setProperty("tabLoading", false);
            view->setProperty("tabFailed", false);
            view->stop();
            view->page()->action(QWebEnginePage::Reload)->setEnabled(true);
            view->page()->action(QWebEnginePage::Stop)->setEnabled(false);
            const int index = m_tabs.indexOf(view);
            if (index >= 0) m_tabBar->setTabLoading(index, false);
            if (view == m_view) syncActiveTab();
        });
        connect(view->page()->action(QWebEnginePage::Reload), &QAction::triggered, this, [view]() {
            if (view->property("tabStopped").toBool() && !view->property("tabHasDocument").toBool())
                view->setUrl(view->property("tabRequestedUrl").toUrl());
        });
        const QPointer<BrowserView> guard(view);
        view->onCloseRequested = [this, guard]() { if (guard) closeTab(m_tabs.indexOf(guard)); };
        connect(view, &QWebEngineView::iconChanged, this, [this, view](const QIcon &icon) {
            const int index = m_tabs.indexOf(view);
            if (index >= 0) m_tabBar->setTabIcon(index, icon);
        });
        connect(view, &QWebEngineView::titleChanged, this, [this, view](const QString &title) {
            const int index = m_tabs.indexOf(view);
            if (index >= 0) {
                m_tabBar->setTabText(index, title);
                m_tabBar->setTabToolTip(index, title);
            }
            if (view == m_view) syncActiveTab();
        });
        connect(view, &QWebEngineView::urlChanged, this, [this, view](const QUrl &url) {
            view->setProperty("tabRequestedUrl", url);
            const QString identity = browserWeaponIdentity(url);
            if (!identity.isEmpty() && !view->property("inventoryTab").toBool())
                view->setProperty("weaponIdentity", identity);
            refreshPageColor(view);
            if (view == m_view) syncActiveTab();
        });
        connect(view->page(), &QWebEnginePage::loadingChanged, this, [this, view](const QWebEngineLoadingInfo &info) {
            const bool started = info.status() == QWebEngineLoadingInfo::LoadStartedStatus;
            if (started) {
                view->setProperty("tabStopped", false);
                view->setProperty("pageColorGeneration", view->property("pageColorGeneration").toInt() + 1);
                view->setProperty("tabRequestedUrl", info.url());
                view->setProperty("tabLoading", true);
                view->setProperty("tabFailed", false);
            } else {
                if (info.status() == QWebEngineLoadingInfo::LoadStoppedStatus &&
                    !view->property("tabStopped").toBool() &&
                    info.url() != view->property("tabRequestedUrl").toUrl()) return;
                if (info.status() == QWebEngineLoadingInfo::LoadSucceededStatus &&
                    info.url().scheme().startsWith("http")) view->setProperty("tabHasDocument", true);
                view->setProperty("tabLoading", false);
                view->setProperty("tabFailed", !view->property("tabStopped").toBool() && info.status() == QWebEngineLoadingInfo::LoadFailedStatus &&
                    !static_cast<BrowserPage *>(view->page())->rejectedNavigation());
            }
            const int index = m_tabs.indexOf(view);
            if (index >= 0) m_tabBar->setTabLoading(index, view->property("tabLoading").toBool());
            refreshPageColor(view);
            if (view == m_view) { ++m_escapeGeneration; syncActiveTab(); }
        });
        connect(view->page(), &QWebEnginePage::renderProcessTerminated, this,
            [this, view](QWebEnginePage::RenderProcessTerminationStatus status, int exitCode) {
                writeFocusTrace("browser.renderer-exited", {{"status", int(status)}, {"exitCode", exitCode}, {"tabbed", true}});
                view->setProperty("tabLoading", false);
                view->setProperty("tabFailed", true);
                const int index = m_tabs.indexOf(view);
                if (index >= 0) m_tabBar->setTabLoading(index, false);
                if (view == m_view) syncActiveTab();
            });
    }

    void navigate(const QUrl &url)
    {
        if (m_tabMode) {
            m_view->setProperty("tabRequestedUrl", url);
            m_view->setProperty("tabLoading", true);
            m_view->setProperty("tabFailed", false);
            syncActiveTab();
            m_view->setUrl(url);
            return;
        }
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
        if (!m_view->property("tabHasDocument").toBool() && url.scheme().startsWith("http"))
            m_stack->setCurrentWidget(m_loadingPage);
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
    void focusPage() {
        if (m_stack->currentWidget() == m_view) m_view->setFocus(Qt::OtherFocusReason);
    }
    bool wantsVisible() const { return m_targetVisible && isVisible() && !isMinimized(); }
    void hideFromController() {
        QScopedValueRollback<bool> guard(m_controllerClosing, true);
        close();
    }
    bool headerHidden() const { return m_headerHidden; }
    bool hasNativeFocus() const {
        if (!isVisible()) return false;
#ifdef Q_OS_WIN
        if (QGuiApplication::platformName() == "windows")
            return GetForegroundWindow() == reinterpret_cast<HWND>(winId());
#endif
        return QGuiApplication::applicationState() == Qt::ApplicationActive && isActiveWindow();
    }
    bool isBrowserMaximized() const { return m_marginMaximized || isMaximized(); }
    Qt::WindowStates browserWindowState() const {
        return windowState() | (m_marginMaximized ? Qt::WindowMaximized : Qt::WindowNoState);
    }

    void settleForRecreation() {
        m_visibility.stop();
        finishVisibility();
        finishMaximizeTransition();
    }

    void refreshAppearance() {
        if (m_visibilityOverlay) cancelVisibilityForUser();
        finishMaximizeTransition();
        const bool maximized = isBrowserMaximized();
        const int previousMargin = m_windowMargin;
        const int previousVerticalMargin = m_verticalMargin;
        m_windowMargin = m_customWindow ? browserWindowHorizontalMargin() : 0;
        m_verticalMargin = m_customWindow ? browserWindowVerticalMargin() : 0;
        m_windowOpacity = m_customWindow ? browserWindowOpacity() / 100.0 : 1.0;
        refreshTabBackground();
        if (m_headerHidden || ((m_windowMargin != previousMargin || m_verticalMargin != previousVerticalMargin) && maximized))
            applyMaximizedState(true, isMinimized());
        if (m_visibility.state() == QAbstractAnimation::Running) applyVisibilityFrame();
        else setWindowOpacity(m_windowOpacity);
        updateWindowShape();
    }

    void restoreRecreatedWindow(const QRect &bounds, Qt::WindowStates state, bool visible, QScreen *targetScreen) {
        m_everShown = true;
        m_restoreState = state & ~Qt::WindowMinimized;
        if (targetScreen) {
            winId();
            windowHandle()->setScreen(targetScreen);
        }
        prepareNativeFrame();
        setGeometry(onScreenBounds(bounds));
        if (!state.testFlag(Qt::WindowMaximized)) {
            m_maximizeRestoreBounds = onScreenBounds(bounds);
            m_hasRestoreBounds = true;
        }
        applyMaximizedState(state.testFlag(Qt::WindowMaximized), false);
        if (visible) reveal();
    }

    void reveal()
    {
        if (m_discardTabsAfterHide) {
            m_visibility.stop();
            m_targetVisible = false;
            finishVisibility();
        }
        beginVisibilityTrace("reveal");
        if (m_targetVisible && isVisible() && !isMinimized()) {
            finishMaximizeTransition();
            if (m_visibility.state() != QAbstractAnimation::Running && !m_visibilityAwaitingFrame)
                setWindowOpacity(m_windowOpacity);
            constrainRestoredWindow();
            if (m_visibility.state() != QAbstractAnimation::Running && !m_visibilityAwaitingFrame)
                flushVisibilityTrace("reveal.already-visible");
            return; // Raising an existing window must preserve the user's size.
        }
        const bool reversing = m_visibility.state() == QAbstractAnimation::Running || m_visibilityAwaitingFrame;
        m_visibility.stop();
        if (!reversing) m_progress = 0;
        m_targetVisible = true;
        if (onVisibilityChanged) onVisibilityChanged();
        {
            QScopedValueRollback<bool> guard(m_applyingVisibility, true);
            applyVisibilityFrame();
            prepareNativeFrame();
            if (!m_everShown) {
                m_everShown = true;
                applyMaximizedState(true, false);
                show();
            } else {
                if (isMinimized()) applyMaximizedState(m_restoreState.testFlag(Qt::WindowMaximized), false);
                constrainRestoredWindow();
                show();
            }
        }
        animateVisibility();
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (watched == centralWidget() && event->type() == QEvent::Paint && m_restoringLiveContent) {
            recordVisibilityTrace("live-content.paint");
            const QPointer<BrowserVisibilityOverlay> overlay = m_visibilityOverlay;
            const quint64 generation = m_liveContentGeneration;
            // The filter runs before paint delivery. Defer removal until the
            // event and backing-store update have returned to the event loop.
            QTimer::singleShot(0, this, [this, overlay, generation]() {
                if (!overlay || overlay != m_visibilityOverlay || !m_restoringLiveContent ||
                    generation != m_liveContentGeneration) return;
                recordVisibilityTrace("live-content.ready");
                clearVisibilityOverlay();
                updateResizeHandles();
                flushVisibilityTrace("animation.finished");
            });
        }
        return QMainWindow::eventFilter(watched, event);
    }

    bool event(QEvent *event) override {
        if (event->type() == QEvent::WindowActivate) recordVisibilityTrace("owner.activate");
        if (event->type() == QEvent::WindowDeactivate) recordVisibilityTrace("owner.deactivate");
        return QMainWindow::event(event);
    }

    void hideEvent(QHideEvent *event) override {
        recordVisibilityTrace("owner.hide-event");
        ++m_escapeGeneration;
        QMainWindow::hideEvent(event);
        if (onVisibilityChanged) onVisibilityChanged();
        if (!m_applyingVisibility) cancelVisibilityForUser();
        // Also clean up if the OS hides the owner instead of using closeEvent.
        if (!m_applyingMaximize) finishMaximizeTransition();
    }
    void resizeEvent(QResizeEvent *event) override
    {
        recordVisibilityTrace("owner.resize-event");
        QMainWindow::resizeEvent(event);
        if (m_visibilityOverlay && m_visibilityOverlay->size() != size())
            cancelVisibilityForUser();
        traceWindowState("resize-event");
        rememberRestoredGeometry();
        updateWindowShape();
        updateResizeHandles();
    }

    void moveEvent(QMoveEvent *event) override
    {
        recordVisibilityTrace("owner.move-event");
        QMainWindow::moveEvent(event);
        if (m_visibilityOverlay && m_visibilityOverlay->pos() != QPoint())
            cancelVisibilityForUser();
        traceWindowState("move-event");
        rememberRestoredGeometry();
    }

    void changeEvent(QEvent *event) override
    {
        QMainWindow::changeEvent(event);
        if (event->type() == QEvent::WindowStateChange && onVisibilityChanged) onVisibilityChanged();
        if (event->type() == QEvent::ActivationChange && !hasNativeFocus()) {
            ++m_escapeGeneration;
            setProperty("browserEscapeSafe", false);
            m_view->page()->runJavaScript("window.__godrollLauncherEscape?.consumeCloseRequest?.()");
            // Activation changes arrive before the new foreground window is
            // settled. Recheck rather than hiding on the transient notification.
            QTimer::singleShot(40, this, [this]() { hideAfterExternalFocusLoss(); });
        }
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
            m_restoreState = m_marginMaximized ? Qt::WindowMaximized
                : restored & (Qt::WindowMaximized | Qt::WindowFullScreen);
            if (windowType() == Qt::Tool && isMaximized() && !m_applyingMaximize) {
                QTimer::singleShot(0, this, [this]() {
                    if (isMaximized() && !m_applyingMaximize && !m_maximizePending)
                        applyMaximizedState(true, isMinimized());
                });
            }
            updateWindowShape();
            updateResizeHandles();
            if (!m_applyingVisibility && isMinimized() && m_visibility.state() == QAbstractAnimation::Running)
                cancelVisibilityForUser();
        }
    }

    void showEvent(QShowEvent *event) override
    {
        recordVisibilityTrace("owner.show-event");
        QMainWindow::showEvent(event);
        if (onVisibilityChanged) onVisibilityChanged();
        updateWindowShape();
        updateResizeHandles();
    }

private:
    void prepareNativeFrame() {
#ifdef Q_OS_WIN
        // Frameless Qt windows can lack WS_THICKFRAME. Hit-test codes alone
        // cannot make such a window resizable by the Windows window manager.
        if (m_frameless && QGuiApplication::platformName() == "windows") {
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
        auto *msg = static_cast<MSG *>(message);
        if (msg->message == WM_SYSCOMMAND && windowType() == Qt::Tool) {
            const auto command = msg->wParam & 0xfff0;
            if (command == SC_MAXIMIZE || (command == SC_RESTORE && m_marginMaximized && !isMinimized())) {
                QTimer::singleShot(0, this, [this, command]() {
                    if ((command == SC_MAXIMIZE) != isBrowserMaximized()) toggleMaximizedAnimated();
                });
                *result = 0;
                return true;
            }
        }
        if (msg->message == WM_GETMINMAXINFO && windowType() == Qt::Tool) {
            MONITORINFO monitor{sizeof(MONITORINFO)};
            if (GetMonitorInfo(MonitorFromWindow(msg->hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) {
                auto *limits = reinterpret_cast<MINMAXINFO *>(msg->lParam);
                const LONG margin = qRound(qMin<qreal>(m_windowMargin,
                    qMax<qreal>(0, (monitor.rcMonitor.right - monitor.rcMonitor.left) / devicePixelRatioF() - minimumWidth()) / 2) * devicePixelRatioF());
                const LONG verticalMargin = qRound(qMin<qreal>(m_verticalMargin,
                    qMax<qreal>(0, (monitor.rcMonitor.bottom - monitor.rcMonitor.top) / devicePixelRatioF() - minimumHeight()) / 2) * devicePixelRatioF());
                // Tool windows use the entire monitor, including the taskbar area.
                const LONG tabAllowance = qMin(verticalMargin,
                    LONG(qRound(maximizedTabAllowance() * devicePixelRatioF())));
                limits->ptMaxPosition = {margin, verticalMargin - tabAllowance};
                limits->ptMaxSize = {monitor.rcMonitor.right - monitor.rcMonitor.left - 2 * margin,
                                     monitor.rcMonitor.bottom - monitor.rcMonitor.top - 2 * verticalMargin + tabAllowance};
                limits->ptMinTrackSize = {qRound(minimumWidth() * devicePixelRatioF()),
                                          qRound(minimumHeight() * devicePixelRatioF())};
                *result = 0;
                return true;
            }
        }
        if (!m_frameless) return QMainWindow::nativeEvent(type, message, result);
        if (msg->message == WM_ENTERSIZEMOVE && m_visibility.state() == QAbstractAnimation::Running)
            cancelVisibilityForUser();
        if (msg->message == WM_ENTERSIZEMOVE && m_maximizePending) {
            finishMaximizeTransition();
        }
        if (msg->message == WM_SETCURSOR && !isBrowserMaximized() && !isFullScreen() &&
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
        if (msg->message == WM_NCHITTEST && !isBrowserMaximized() && !isFullScreen() &&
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
        beginVisibilityTrace("close");
        if (!m_controllerClosing) setProperty("launcherPreviewDismissed", true);
        writeFocusTrace("browser.close", {{"window", objectName()}, {"visible", isVisible()},
                         {"targetVisible", m_targetVisible}, {"nativeFocus", hasNativeFocus()}});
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
        if (!m_targetVisible) {
            recordVisibilityTrace("close.already-closing");
            if (m_visibility.state() != QAbstractAnimation::Running && !m_visibilityAwaitingFrame)
                flushVisibilityTrace("close.already-hidden");
            return;
        }
        const bool reversing = m_visibility.state() == QAbstractAnimation::Running || m_visibilityAwaitingFrame;
        m_visibility.stop();
        if (!reversing) m_progress = 1;
        m_targetVisible = false;
        if (onVisibilityChanged) onVisibilityChanged();
        applyVisibilityFrame();
        animateVisibility();
    }

private:
    void hideAfterExternalFocusLoss() {
        if (windowType() != Qt::Tool || !m_targetVisible || !isVisible() || isMinimized() ||
            hasNativeFocus() || m_applyingVisibility || m_applyingMaximize ||
            QApplication::activePopupWidget() || QApplication::activeModalWidget()) return;
#ifdef Q_OS_WIN
        const HWND foreground = GetForegroundWindow();
        if (!foreground) return;
        DWORD foregroundPid = 0;
        GetWindowThreadProcessId(foreground, &foregroundPid);
        // Preserve menus, OAuth dialogs, other browser windows, and the
        // launcher's weapon-selection/preview workflow.
        if (!foregroundPid || foregroundPid == DWORD(QCoreApplication::applicationPid()) ||
            foregroundPid == qApp->property("browserLauncherPid").toULongLong()) return;
#else
        if (QGuiApplication::applicationState() == Qt::ApplicationActive) return;
#endif
        beginVisibilityTrace("focus-loss.external");
        // External focus loss is immediate, but must settle the visibility
        // state machine as well as the native window. A later reveal starts
        // from zero instead of reversing an unfinished visible transition.
        m_visibility.stop();
        m_targetVisible = false;
        m_progress = 0;
        setWindowOpacity(0);
        recordVisibilityTrace("focus-loss.instant-hide");
        finishVisibility();
    }

    void beginVisibilityTrace(const char *request) {
        if (!m_visibilityTraceClock.isValid()) m_visibilityTraceClock.start();
        recordVisibilityTrace(request);
    }

    void recordVisibilityTrace(const char *event) {
        if (!m_visibilityTraceClock.isValid() || m_visibilityTrace.size() >= 256) return;
        QJsonObject frame{{"event", event}, {"elapsedUs", double(m_visibilityTraceClock.nsecsElapsed() / 1000)},
            {"progress", m_progress}, {"targetVisible", m_targetVisible},
            {"ownerVisible", isVisible()}, {"ownerOpacity", windowOpacity()},
            {"preferredOpacity", m_windowOpacity}, {"applyingVisibility", m_applyingVisibility},
            {"animationState", int(m_visibility.state())}, {"windowState", int(windowState())},
            {"overlayVisible", m_visibilityOverlay && m_visibilityOverlay->isVisible()},
            {"geometry", QJsonArray{x(), y(), width(), height()}}};
        const qreal ownerAlpha = isVisible() ? windowOpacity() : 0.0;
        const qreal overlayAlpha = m_visibilityOverlay && m_visibilityOverlay->isWindow() && m_visibilityOverlay->isVisible()
            ? m_visibilityOverlay->lastPaintedOpacity() * m_visibilityOverlay->windowOpacity() : 0.0;
        frame["awaitingFirstFrame"] = m_visibilityAwaitingFrame;
        frame["overlayIndependentWindow"] = m_visibilityOverlay && m_visibilityOverlay->isWindow();
        frame["overlayRequestedPaintAlpha"] = m_visibilityOverlay ? m_visibilityOverlay->requestedPaintOpacity() : 0.0;
        frame["overlayLastPaintedAlpha"] = m_visibilityOverlay ? m_visibilityOverlay->lastPaintedOpacity() : 0.0;
        frame["overlayWindowOpacity"] = m_visibilityOverlay ? m_visibilityOverlay->windowOpacity() : 0.0;
        // Estimate for opaque snapshot pixels overlapping the live surface,
        // not a measurement of DWM's final output or transparent tab corners.
        frame["opaqueOverlapAlphaEstimate"] = overlayAlpha + ownerAlpha * (1.0 - overlayAlpha);
        frame["bothSurfacesHaveAlpha"] = ownerAlpha > 0 && overlayAlpha > 0;
#ifdef Q_OS_WIN
        const auto nativeAlpha = [](WId id) {
            QJsonObject result;
            if (!id) return result;
            const HWND hwnd = reinterpret_cast<HWND>(id);
            const LONG_PTR style = GetWindowLongPtr(hwnd, GWL_EXSTYLE);
            result["layered"] = bool(style & WS_EX_LAYERED);
            result["topmost"] = bool(style & WS_EX_TOPMOST);
            result["noActivate"] = bool(style & WS_EX_NOACTIVATE);
            COLORREF colorKey = 0;
            BYTE alpha = 0;
            DWORD flags = 0;
            SetLastError(ERROR_SUCCESS);
            const BOOL valid = GetLayeredWindowAttributes(hwnd, &colorKey, &alpha, &flags);
            result["attributesReadable"] = bool(valid);
            if (valid) {
                result["flags"] = int(flags);
                result["constantAlphaEnabled"] = bool(flags & LWA_ALPHA);
                if (flags & LWA_ALPHA) result["constantAlpha"] = double(alpha) / 255.0;
            } else {
                // Per-pixel layered surfaces may not expose a constant alpha.
                // Failure must not be reported as alpha=1.
                result["error"] = int(GetLastError());
            }
            return result;
        };
        frame["ownerNativeAlpha"] = nativeAlpha(internalWinId());
        if (m_visibilityOverlay) frame["overlayNativeAlpha"] = nativeAlpha(m_visibilityOverlay->internalWinId());
        frame["foregroundHwnd"] = QString::number(quintptr(GetForegroundWindow()), 16);
        if (internalWinId()) {
            frame["ownerHwnd"] = QString::number(quintptr(internalWinId()), 16);
            frame["nativeVisible"] = bool(IsWindowVisible(reinterpret_cast<HWND>(internalWinId())));
        }
#endif
        m_visibilityTrace.append(frame);
    }

    void flushVisibilityTrace(const char *reason) {
        if (!m_visibilityTraceClock.isValid()) return;
        recordVisibilityTrace(reason);
        writeFocusTrace("browser.visibility.timeline", {{"window", objectName()},
            {"reason", reason}, {"frames", m_visibilityTrace}});
        m_visibilityTrace = QJsonArray();
        m_visibilityTraceClock.invalidate();
    }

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
            workAreas.append(display->geometry());
        return BrowserResize::constrainedBounds(bounds, workAreas);
    }

    void constrainRestoredWindow() {
        if (isBrowserMaximized() || isMinimized() || isFullScreen() || m_maximizePending) return;
        const QRect bounded = onScreenBounds(geometry());
        if (bounded == geometry()) return;
        traceWindowState("offscreen-recovery");
        // Extremely small work areas still need the whole window reachable.
        setMinimumSize(500, 500);
        setGeometry(bounded);
        m_maximizeRestoreBounds = bounded;
    }

    void rememberRestoredGeometry() {
        if (isVisible() && m_everShown && !m_applyingVisibility &&
            !m_maximizePending && !m_applyingMaximize && !isBrowserMaximized() &&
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
        const QRect start = geometry();
        if (m_maximizePending) {
            m_maximizeAnimation.stop();
            m_maximizeTarget = !m_maximizeTarget;
        } else {
            m_maximizeTarget = !isBrowserMaximized();
            // Only a settled normal window may replace the restore rectangle.
            if (!isBrowserMaximized()) {
                m_maximizeRestoreBounds = geometry();
                m_hasRestoreBounds = true;
                saveRestoredGeometry();
            } else if (!m_hasRestoreBounds || !m_maximizeRestoreBounds.isValid())
                // Use the current monitor, not the one used by hidden warm-up.
                m_maximizeRestoreBounds = BrowserResize::defaultRestoredBounds(screen()->geometry());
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
        const QRect destination = m_maximizeTarget ? maximizedWindowBounds() : m_maximizeRestoreBounds;
        {
            QScopedValueRollback<bool> guard(m_applyingMaximize, true);
            // Animate the actual client rectangle. Native maximized windows
            // must first become normal without changing the starting bounds.
            m_marginMaximized = false;
#ifdef Q_OS_WIN
            if (isMaximized() && isVisible() && QGuiApplication::platformName() == "windows")
                ShowWindow(reinterpret_cast<HWND>(winId()), SW_SHOWNOACTIVATE);
#endif
            setWindowState(Qt::WindowNoState);
            setGeometry(start);
            setProperty("browserMarginMaximized", false);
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

    void applyMaximizedState(bool maximize, bool keepMinimized) {
        QScopedValueRollback<bool> guard(m_applyingMaximize, true);
        // All Tool windows use explicit monitor geometry, including zero margin.
        // Native maximization can reapply the taskbar work area asynchronously.
        // Standard windows retain the platform's normal maximization behavior.
        const QRect destination = maximize ? maximizedWindowBounds() : m_maximizeRestoreBounds;
        m_marginMaximized = maximize && windowType() == Qt::Tool;
        const auto nativeState = maximize && !m_marginMaximized ? Qt::WindowMaximized : Qt::WindowNoState;
#ifdef Q_OS_WIN
        if (m_frameless && isVisible() && !keepMinimized && QGuiApplication::platformName() == "windows") {
            ShowWindow(reinterpret_cast<HWND>(winId()), nativeState == Qt::WindowMaximized ? SW_MAXIMIZE : SW_SHOWNOACTIVATE);
        }
#endif
        setWindowState(nativeState | (keepMinimized ? Qt::WindowMinimized : Qt::WindowNoState));
        if (nativeState == Qt::WindowNoState) setGeometry(destination);
        m_restoreState = maximize ? Qt::WindowMaximized : Qt::WindowNoState;
        setProperty("browserMarginMaximized", m_marginMaximized);
        updateWindowShape();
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
        setMinimumSize(500, 500);
        applyMaximizedState(m_maximizeTarget, keepMinimized);
        traceWindowState("after-set-geometry");
        if (wasVisible && !keepMinimized) show();
        m_maximizePending = false;
        setProperty("browserMaximizeTarget", QVariant());
        updateWindowShape();
        updateResizeHandles();
        setWindowOpacity(m_windowOpacity);
        if (centralWidget() && centralWidget()->layout()) centralWidget()->layout()->activate();
        bool restoreConfirmed = !m_maximizeTarget && !keepMinimized && !isMaximized() &&
            !isMinimized() && geometry() == m_maximizeRestoreBounds;
#ifdef Q_OS_WIN
        if (restoreConfirmed && wasVisible && QGuiApplication::platformName() == "windows") {
            const auto hwnd = reinterpret_cast<HWND>(winId());
            RECT bounds{};
            restoreConfirmed = !IsZoomed(hwnd) && !IsIconic(hwnd) && GetWindowRect(hwnd, &bounds);
            if (restoreConfirmed && m_frameless)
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
        if (m_visibilityOverlay) { clearMask(); return; }
        if (!m_frameless || (isMaximized() && m_windowMargin == 0 && m_verticalMargin == 0) || isFullScreen()) {
            if (!mask().isEmpty()) clearMask();
            return;
        }
        // Clip the actual native window, including the WebEngine surface.
        // A stylesheet radius alone does not clip child content or input.
        QPainterPath outline;
        outline.addRoundedRect(QRectF(rect()), 4, 4);
        QRegion rounded(outline.toFillPolygon().toPolygon());
        if (m_tabMode) rounded |= QRect(0, 0, 4, 4);
        if (m_customWindow && m_headerHidden && m_tabStrip && (m_windowMargin > 0 || m_verticalMargin > 0)) {
            const QRect stripBounds(m_tabStrip->mapTo(this, QPoint()), m_tabStrip->size());
            QRegion controls = m_tabBar->surfaceRegion().translated(m_tabBar->mapTo(this, QPoint()));
            if (auto *close = m_tabStrip->findChild<QAbstractButton *>("browserCloseAllTabs")) {
                QPainterPath closeShape;
                closeShape.addRoundedRect(QRectF(QRect(close->mapTo(this, QPoint()), close->size())).adjusted(2, 2, -2, -2), 6, 6);
                controls |= QRegion(closeShape.toFillPolygon().toPolygon());
            }
            rounded -= QRegion(stripBounds).subtracted(controls);
            // The page starts below the transparent tab strip, so its exposed
            // upper-right corner needs its own clip, not the window's top edge.
            const QRect contentBounds(m_stack->mapTo(this, QPoint()), m_stack->size());
            QPainterPath contentOutline;
            constexpr int contentRadius = 4;
            contentOutline.addRoundedRect(QRectF(contentBounds), contentRadius, contentRadius);
            const QRegion contentShape(contentOutline.toFillPolygon().toPolygon());
            const QRegion upperRight(QRect(contentBounds.right() - contentRadius + 1,
                contentBounds.top(), contentRadius, contentRadius));
            rounded -= upperRight.subtracted(contentShape);
        }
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
        if (m_restoringLiveContent) {
            m_restoringLiveContent = false;
            ++m_liveContentGeneration;
            centralWidget()->hide();
        }
        if (!m_visibilityOverlay && isVisible()) {
            // QWidget::grab captures the backing store independently of the
            // native window opacity. Reuse this frame when direction reverses.
            const QPixmap snapshot = grab();
            recordVisibilityTrace("snapshot.captured");
            if (!snapshot.isNull()) {
                m_visibilityOverlay = new BrowserVisibilityOverlay(this, snapshot);
                // Live content and snapshot share one native opacity. Hide the
                // live widgets before painting the snapshot, so alpha cannot
                // accumulate across two independently composited windows.
                auto policy = centralWidget()->sizePolicy();
                policy.setRetainSizeWhenHidden(true);
                centralWidget()->setSizePolicy(policy);
                centralWidget()->hide();
                m_restoreHeaderlessClose = m_headerlessClose && m_headerlessClose->isVisible();
                if (m_headerlessClose) m_headerlessClose->hide();
                clearMask();
                update();
                m_visibilityOverlay->trace = [this](const char *event) { recordVisibilityTrace(event); };
                m_visibilityAwaitingFrame = true;
                const QPointer<BrowserVisibilityOverlay> overlay = m_visibilityOverlay;
                m_visibilityOverlay->firstFrameReady = [this, overlay]() {
                    if (!overlay || overlay != m_visibilityOverlay || !m_visibilityAwaitingFrame) return;
                    m_visibilityAwaitingFrame = false;
                    recordVisibilityTrace("snapshot.first-frame-ready");
                    recordVisibilityTrace("snapshot.handoff");
                    startVisibilityMotion();
                };
                m_visibilityOverlay->setProgress(m_progress);
                m_visibilityOverlay->show();
                m_visibilityOverlay->raise();
                // A minimized/unexposed surface may never paint. Settle safely
                // instead of leaving a pending transition indefinitely.
                QTimer::singleShot(500, this, [this, overlay]() {
                    if (!overlay || overlay != m_visibilityOverlay || !m_visibilityAwaitingFrame) return;
                    recordVisibilityTrace("snapshot.first-frame-timeout");
                    finishVisibility();
                });
            }
        }
        if (m_visibilityAwaitingFrame) { updateResizeHandles(); return; }
        startVisibilityMotion();
    }

    void startVisibilityMotion() {
        {
            // Reconfiguring a stopped QVariantAnimation also emits valueChanged
            // at its old playhead. Do not let that overwrite our reversal point.
            const QSignalBlocker blocker(&m_visibility);
            m_visibility.setStartValue(m_progress);
            m_visibility.setEndValue(m_targetVisible ? 1.0 : 0.0);
            m_visibility.setDuration(qMax(1, qRound((m_targetVisible ? 125 : 100) *
                                                  (m_targetVisible ? 1 - m_progress : m_progress))));
            m_visibility.setEasingCurve(m_targetVisible ? QEasingCurve::OutCubic : QEasingCurve::InCubic);
        }
        m_visibility.start();
        recordVisibilityTrace("animation.started");
        updateResizeHandles();
    }

    void applyVisibilityFrame() {
        // Visibility shortcuts never resize, move, restore or maximize an
        // existing window. Native geometry changes also relayout Chromium.
        if (m_visibilityOverlay) {
            m_visibilityOverlay->setProgress(m_progress);
        }
        setWindowOpacity(m_progress * m_windowOpacity);
        recordVisibilityTrace("animation.frame");
    }

    void finishVisibility() {
        QScopedValueRollback<bool> guard(m_applyingVisibility, true);
        m_progress = m_targetVisible ? 1 : 0;
        if (!m_targetVisible) {
            // Finish the snapshot before hiding its native owner. Never restore
            // the owner's opacity during the close handoff.
            hide();
            clearVisibilityOverlay();
            discardClosedTabsAfterHide();
        } else {
            recordVisibilityTrace("owner.restore-opacity-before");
            setWindowOpacity(m_windowOpacity);
            recordVisibilityTrace("owner.restore-opacity-after");
            if (m_visibilityOverlay && isVisible()) {
                m_restoringLiveContent = true;
                const quint64 generation = ++m_liveContentGeneration;
                const QPointer<BrowserVisibilityOverlay> overlay = m_visibilityOverlay;
                m_visibilityOverlay->setProgress(1.0);
                m_visibilityOverlay->repaint();
                centralWidget()->show();
                m_visibilityOverlay->raise();
                centralWidget()->update();
                recordVisibilityTrace("live-content.restore-request");
                // Do not strand an overlay if the OS stops delivering paints.
                QTimer::singleShot(500, this, [this, overlay, generation]() {
                    if (!overlay || overlay != m_visibilityOverlay || !m_restoringLiveContent ||
                        generation != m_liveContentGeneration) return;
                    recordVisibilityTrace("live-content.paint-timeout");
                    clearVisibilityOverlay();
                    updateResizeHandles();
                    flushVisibilityTrace("animation.finished");
                });
                return;
            }
            clearVisibilityOverlay();
        }
        updateResizeHandles();
        flushVisibilityTrace("animation.finished");
    }

    void clearVisibilityOverlay() {
        m_restoringLiveContent = false;
        ++m_liveContentGeneration;
        m_visibilityAwaitingFrame = false;
        if (!m_visibilityOverlay) return;
        m_visibilityOverlay->firstFrameReady = {};
        m_visibilityOverlay->hide();
        m_visibilityOverlay->trace = {};
        m_visibilityOverlay->deleteLater();
        m_visibilityOverlay = nullptr;
        centralWidget()->show();
        if (m_headerlessClose && m_restoreHeaderlessClose) m_headerlessClose->show();
        updateWindowShape();
        update();
        if (m_targetVisible && isVisible()) focusPage();
    }

    void cancelVisibilityForUser() {
        recordVisibilityTrace("animation.cancel-request");
        m_visibility.stop();
        m_targetVisible = isVisible();
        m_progress = 1;
        setWindowOpacity(m_windowOpacity);
        clearVisibilityOverlay();
        discardClosedTabsAfterHide();
        updateResizeHandles();
        flushVisibilityTrace("animation.cancelled");
    }

    void updateResizeHandles() {
        if (m_headerlessClose) {
            m_headerlessClose->move(width() - m_headerlessClose->width() - 8, 8);
            m_headerlessClose->raise();
        }
        const int edge = BrowserResize::Edge, corner = BrowserResize::Corner;
        const QRect areas[] = {
            {0, corner, edge, qMax(0, height() - 2 * corner)},
            {width() - edge, corner, edge, qMax(0, height() - 2 * corner)},
            {corner, 0, qMax(0, width() - 2 * corner), edge},
            {corner, height() - edge, qMax(0, width() - 2 * corner), edge},
            {0, 0, corner, corner}, {width() - corner, 0, corner, corner},
            {0, height() - corner, corner, corner}, {width() - corner, height() - corner, corner, corner}
        };
        const bool enabled = m_frameless && !isBrowserMaximized() && !isFullScreen() &&
            m_visibility.state() != QAbstractAnimation::Running && !m_visibilityAwaitingFrame && !m_maximizePending;
        for (int i = 0; i < m_resizeHandles.size(); ++i) {
            m_resizeHandles[i]->setGeometry(areas[i]);
            m_resizeHandles[i]->setVisible(enabled);
            m_resizeHandles[i]->raise();
        }
    }

    int maximizedTabAllowance() const {
        return m_customWindow && m_tabStrip ? qMax(0, m_tabStrip->sizeHint().height() / 2) : 0;
    }

    QRect maximizedWindowBounds() const {
        const QRect bounds = screen()->geometry();
        const int margin = qMin(m_windowMargin, qMax(0, (bounds.width() - minimumWidth()) / 2));
        const int verticalMargin = qMin(m_verticalMargin, qMax(0, (bounds.height() - minimumHeight()) / 2));
        // Let tabs occupy the upper margin without moving the bottom edge or
        // placing controls outside the monitor when the margin is smaller.
        const int topMargin = qMax(0, verticalMargin - maximizedTabAllowance());
        return bounds.adjusted(margin, topMargin, -margin, -verticalMargin);
    }

    BrowserView *m_view;
    QWidget *m_headerlessClose = nullptr;
    bool m_escapePollPending = false;
    quint64 m_escapeGeneration = 0;
    QStackedWidget *m_stack;
    const bool m_tabMode;
    QWebEngineProfile *m_profile;
    BrowserNavigationPolicy m_navigationPolicy;
    void applyThemeBackground() {
        const QColor color = browserThemeBackground().color();
        m_loadingPage->setStyleSheet(QString("background: %1; color: #aaaaaa; font-family: 'Space Grotesk';").arg(color.name()));
        m_errorPage->setStyleSheet(QString("background: %1; color: white; font-family: 'Space Grotesk';").arg(color.name()));
        m_view->page()->setBackgroundColor(color);
        for (auto *view : m_tabs) view->page()->setBackgroundColor(color);
        refreshTabBackground();
        update();
    }
    void refreshTabBackground() {
        if (!m_tabStrip) return;
        const bool transparent = m_customWindow && m_headerHidden && (m_windowMargin > 0 || m_verticalMargin > 0);
        m_tabStrip->setStyleSheet(QString("#browserTabStrip { background: %1; }")
            .arg(transparent ? QStringLiteral("transparent") : browserThemeBackground().color().name()));
        m_tabBar->setTransparentBackground(transparent);
        update();
    }
    void paintEvent(QPaintEvent *event) override {
        if (m_visibilityOverlay) {
            QPainter painter(this);
            painter.setCompositionMode(QPainter::CompositionMode_Source);
            painter.fillRect(rect(), Qt::transparent);
            return;
        }
        if (!m_customWindow || !m_tabMode) {
            QMainWindow::paintEvent(event);
            return;
        }
        QPainter painter(this);
        // Clear old opaque pixels as well as skipping new background paint.
        // GPU-composited backing stores can retain the previous frame otherwise.
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.fillRect(rect(), Qt::transparent);
        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
        QRegion background(rect());
        if (m_headerHidden && m_tabStrip && (m_windowMargin > 0 || m_verticalMargin > 0))
            background -= QRect(m_tabStrip->mapTo(this, QPoint()), m_tabStrip->size());
        painter.setClipRegion(background);
        painter.fillRect(rect(), browserThemeBackground().color());
    }
    QWidget *m_tabStrip = nullptr;
    BrowserTabs *m_tabBar = nullptr;
    QList<BrowserView *> m_tabs;
    QWidget *m_errorPage = nullptr;
    bool m_stickyInventory = LauncherSettings().value("stickyInventoryTab", false).toBool();
    QWidget *m_loadingPage = nullptr;
    QLabel *m_errorMessage = nullptr;
    BrowserTitleBar *m_titleBar = nullptr;
    QLabel *m_originLabel = nullptr;
    const bool m_customWindow = customBrowserWindowEnabled();
    const bool m_headerHidden = browserHeaderHidden();
    const bool m_frameless = m_customWindow || m_headerHidden;
    int m_windowMargin = m_customWindow ? browserWindowHorizontalMargin() : 0;
    int m_verticalMargin = m_customWindow ? browserWindowVerticalMargin() : 0;
    qreal m_windowOpacity = m_customWindow ? browserWindowOpacity() / 100.0 : 1.0;
    QList<ResizeHandle *> m_resizeHandles;
    QVariantAnimation m_visibility;
    bool m_visibilityAwaitingFrame = false;
    QElapsedTimer m_visibilityTraceClock;
    QJsonArray m_visibilityTrace;
    QPointer<BrowserVisibilityOverlay> m_visibilityOverlay;
    bool m_restoreHeaderlessClose = false;
    bool m_discardTabsAfterHide = false;
    bool m_restoringLiveContent = false;
    quint64 m_liveContentGeneration = 0;
    QVariantAnimation m_maximizeAnimation;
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
    bool m_controllerClosing = false;
    Qt::WindowStates m_restoreState = Qt::WindowMaximized;
    bool m_everShown = false;
    bool m_marginMaximized = false;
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
                           QString title = "Browser", bool tabs = false)
        : m_session(std::move(session)), m_policy(resolvedPolicy(std::move(policy))),
          m_name(std::move(name)), m_title(std::move(title)), m_tabMode(tabs) {}

    bool ensureWindow() override
    {
        if (m_window)
            return true;
        auto *profile = m_session->profile();
        if (!profile)
            return false;
        m_window = std::make_unique<BrowserWindow>(profile, m_policy, m_name, m_title, m_tabMode);
        m_window->onNewWeaponTab = m_newTabHandler;
        m_window->onVisibilityChanged = m_visibilityHandler;
        return true;
    }
    QUrl currentUrl() const override { return m_window ? m_window->currentUrl() : QUrl(); }
    bool canRestoreBrowserWindow() const override {
        return m_window && !m_window->property("launcherPreviewDismissed").toBool() &&
            (m_window->requestedUrl().scheme() == "https" || m_window->requestedUrl().scheme() == "http");
    }
    QUrl requestedUrl() const override { return m_window ? m_window->requestedUrl() : QUrl(); }
    bool isLoading() const override { return m_window && m_window->isLoading(); }
    bool isVisible() const override {
        return m_window && m_window->wantsVisible();
    }
    bool isForeground() const override {
        if (!isVisible()) return false;
#ifdef Q_OS_WIN
        if (QGuiApplication::platformName() == "windows")
            return GetForegroundWindow() == reinterpret_cast<HWND>(m_window->winId());
#endif
        return QGuiApplication::applicationState() == Qt::ApplicationActive &&
               QApplication::activeWindow() == m_window.get();
    }
    void closeWindow() override {
        if (m_window)
            m_window->hideFromController();
    }
    void refreshAppearance() override {
        if (m_window) m_window->refreshAppearance();
    }
    bool recreateWindow() override {
        if (!m_window) return true;
        m_window->settleForRecreation();
        const bool visible = m_window->wantsVisible();
        const bool previewDismissed = m_window->property("launcherPreviewDismissed").toBool();
        const auto tabs = m_window->tabDestinations();
        const int activeTab = m_window->activeTabIndex();
        const QRect bounds = m_window->geometry();
        auto state = m_window->browserWindowState();
        const QPointer<QScreen> targetScreen = m_window->screen();
        // A headerless window has no title-bar move/restore affordance. Keep it
        // maximized across style changes; native header restoration also needs
        // fresh bounds rather than the previous non-client rectangle.
        if (browserHeaderHidden() ||
            (!customBrowserWindowEnabled() && m_window->headerHidden() != browserHeaderHidden()))
            state = Qt::WindowMaximized;
        const QUrl destination = m_window->isLoading()
            ? m_window->requestedUrl() : m_window->currentUrl();
        m_window.reset();
        if (!ensureWindow()) return false;
        m_window->setProperty("launcherPreviewDismissed", previewDismissed);
        if (m_tabMode) {
            for (const auto &tab : tabs) m_window->openTab(tab.first, tab.second);
            m_window->activateTabIndex(activeTab);
        } else if (destination.isValid() && !destination.isEmpty())
            m_window->navigate(destination);
        m_window->restoreRecreatedWindow(bounds, state, visible, targetScreen.data());
        return true;
    }
    void navigate(const QUrl &url) override { m_window->navigate(url); }
    void openTab(const QUrl &url, bool inventory, bool forceNew = false) override {
        if (ensureWindow()) m_window->openTab(url, inventory, forceNew);
    }
    bool hasInventoryTab() const override { return m_window && m_window->hasInventoryTab(); }
    void setNewWeaponTabHandler(std::function<void()> handler) override {
        m_newTabHandler = std::move(handler);
        if (m_window) m_window->onNewWeaponTab = m_newTabHandler;
    }
    bool inventoryTabActive() const override { return m_window && m_window->inventoryTabActive(); }
    void setVisibilityHandler(std::function<void()> handler) override {
        m_visibilityHandler = std::move(handler);
        if (m_window) m_window->onVisibilityChanged = m_visibilityHandler;
    }
    bool showExistingToolWindowWithoutActivation() override {
        if (!m_window || m_window->windowType() != Qt::Tool ||
            m_window->property("launcherPreviewDismissed").toBool() ||
            m_window->requestedUrl().isEmpty() || m_window->requestedUrl() == QUrl("about:blank"))
            return false;
        const bool previous = m_window->testAttribute(Qt::WA_ShowWithoutActivating);
        m_window->setAttribute(Qt::WA_ShowWithoutActivating, true);
        m_window->reveal();
#ifdef Q_OS_WIN
        if (QGuiApplication::platformName() == "windows")
            SetWindowPos(reinterpret_cast<HWND>(m_window->winId()), HWND_TOP, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        else
#endif
            m_window->raise();
        m_window->setAttribute(Qt::WA_ShowWithoutActivating, previous);
        return true;
    }
    void showMaximizedAndActivate() override
    {
        m_window->setProperty("launcherPreviewDismissed", false);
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
    std::function<void()> m_newTabHandler;
    std::function<void()> m_visibilityHandler;
    BrowserNavigationPolicy m_policy;
    QString m_name;
    QString m_title;
    bool m_tabMode = false;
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
        std::make_unique<EmbeddedBrowserBackend>(session, policy, "godrollInventoryBrowser", "My Inventory"),
        std::make_unique<EmbeddedBrowserBackend>(session, policy, "godrollTabbedBrowser", "Godroll.tv", true)
    };
}

