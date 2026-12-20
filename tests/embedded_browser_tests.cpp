#include <QtTest>
#include <QCloseEvent>
#include <QContextMenuEvent>
#include <QMenu>
#include <QTabBar>
#include <QApplication>
#include <QStandardPaths>
#include <QLabel>
#include <QTcpServer>
#include <QTcpSocket>
#include <QStackedWidget>
#include <QWebEnginePage>
#include <QWebEngineHistory>
#include <QWebEngineProfile>
#include <QWebEngineView>
#include <QWebEngineSettings>
#include <QWebEngineUrlRequestInterceptor>
#include <QWebEngineUrlRequestInfo>
#include <QShortcut>
#include <QScopeGuard>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QElapsedTimer>
#include <QTimer>
#include <QAbstractButton>
#include <QVariantAnimation>
#ifdef Q_OS_WIN
#include <Windows.h>
#endif
#include "embeddedbrowserwindow.h"
#include "browserresize.h"
#include "browserwindowpreferences.h"
#include "browserpagecolor.h"
#include "browsercolors.h"
#include "browserweaponidentity.h"

namespace {
BrowserNavigationPolicy testNavigationPolicy(QList<QUrl> *external = nullptr) {
    return {
        [](const QUrl &url) {
            return isInternalBrowserUrl(url) ||
                (url.scheme() == "http" && url.host() == "127.0.0.1");
        },
        [external](const QUrl &url) {
            if (external) external->append(url);
            return true; // Never open the user's browser from a test.
        },
        true // Existing strict-routing fixtures explicitly opt into that policy.
    };
}
}

class EmbeddedBrowserTests : public QObject {
    Q_OBJECT
private slots:
    void closeShortcutHidesPinnedInventoryWithoutDiscardingTabs() {
        LauncherSettings settings;
        const auto previous = settings.value("stickyInventoryTab");
        const auto restore = qScopeGuard([&]() {
            if (previous.isValid()) settings.setValue("stickyInventoryTab", previous);
            else settings.remove("stickyInventoryTab");
        });
        settings.setValue("stickyInventoryTab", true);
        struct BlockNetwork final : QWebEngineUrlRequestInterceptor {
            void interceptRequest(QWebEngineUrlRequestInfo &info) override { info.block(true); }
        } interceptor;
        auto backends = createEmbeddedBrowserBackends(testNavigationPolicy());
        QVERIFY(backends.tabs->ensureWindow());
        QWidget *window = nullptr;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollTabbedBrowser") window = candidate;
        QVERIFY(window);
        window->findChild<QWebEngineView *>()->page()->profile()->setUrlRequestInterceptor(&interceptor);
        backends.tabs->openTab(QUrl("https://godroll.tv/my-inventory"), true);
        backends.tabs->openTab(QUrl("https://godroll.tv/123"), false);
        auto *tabs = window->findChild<QTabBar *>("browserTabs");
        QVERIFY(tabs);
        tabs->setCurrentIndex(0);
        backends.tabs->showMaximizedAndActivate();
        QTRY_VERIFY(window->isActiveWindow());
        QTest::keySequence(window, QKeySequence("Ctrl+W"));
        QTRY_VERIFY(!backends.tabs->isVisible());
        // The backend reports the target state before the hide animation ends.
        QTRY_VERIFY(!window->isVisible());
        QCOMPARE(tabs->count(), 2);
        QVERIFY(backends.tabs->hasInventoryTab());
        QVERIFY(backends.tabs->canRestoreBrowserWindow());
        backends.tabs->showMaximizedAndActivate();
        QTRY_VERIFY(window->isVisible());
        // Offscreen has no window manager to reactivate a restored window.
        if (QGuiApplication::platformName() == "offscreen")
            QApplication::setActiveWindow(window);
        QTRY_VERIFY(window->isActiveWindow());
        QCOMPARE(tabs->currentIndex(), 0);
        tabs->setCurrentIndex(1);
        QTest::keySequence(window, QKeySequence("Ctrl+W"));
        QTRY_COMPARE(tabs->count(), 1);
        QVERIFY(backends.tabs->isVisible());
        QVERIFY(backends.tabs->hasInventoryTab());
    }

    void stickyInventoryPersistsAndSurvivesCloseAll() {
        LauncherSettings settings;
        settings.remove("stickyInventoryTab");
        struct BlockNetwork final : QWebEngineUrlRequestInterceptor {
            void interceptRequest(QWebEngineUrlRequestInfo &info) override { info.block(true); }
        } interceptor;
        for (int pass = 0; pass < 2; ++pass) {
            auto backends = createEmbeddedBrowserBackends(testNavigationPolicy());
            QVERIFY(backends.tabs->ensureWindow());
            QWidget *window = nullptr;
            for (auto *candidate : QApplication::topLevelWidgets())
                if (candidate->objectName() == "godrollTabbedBrowser") window = candidate;
            QVERIFY(window);
            window->findChild<QWebEngineView *>()->page()->profile()->setUrlRequestInterceptor(&interceptor);
            backends.tabs->openTab(QUrl("https://godroll.tv/my-inventory"), true);
            backends.tabs->openTab(QUrl("https://godroll.tv/123"), false);
            auto *tabs = window->findChild<QTabBar *>("browserTabs");
            QContextMenuEvent event(QContextMenuEvent::Mouse, tabs->tabRect(0).center(), QPoint(20, 20));
            QApplication::sendEvent(tabs, &event);
            auto *menu = window->findChild<QMenu *>("browserTabContextMenu");
            QVERIFY(menu);
            auto *sticky = menu->findChild<QAction *>("stickyInventoryTab");
            QVERIFY(sticky);
            QCOMPARE(sticky->text(), pass == 1 ? QStringLiteral("Unpin") : QStringLiteral("Pin"));
            QVERIFY(!sticky->icon().pixmap(24, 24).isNull());
            if (pass == 0) sticky->trigger();
            QVERIFY(!menu->findChild<QAction *>("closeContextTab")->isEnabled());
            auto *close = qobject_cast<QAbstractButton *>(tabs->tabButton(0, QTabBar::RightSide));
            QVERIFY(!close->isEnabled());
            close->click();
            QCOMPARE(tabs->count(), 2);
            if (pass == 0) {
                auto *closeAll = window->findChild<QAbstractButton *>("browserCloseAllTabs");
                QVERIFY(closeAll);
                closeAll->click();
                QCOMPARE(tabs->count(), 1);
                QVERIFY(backends.tabs->hasInventoryTab());
            }
            if (pass == 1) {
                sticky->trigger();
                QVERIFY(close->isEnabled());
                close->click();
                QCOMPARE(tabs->count(), 1);
                QVERIFY(!backends.tabs->hasInventoryTab());
            }
            delete menu;
        }
        settings.remove("stickyInventoryTab");
    }

    void tabContextMenuTargetsClickedViewAndProtectsInventory() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, &server, [&]() {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket]() {
                    socket->readAll();
                    socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 13\r\nConnection: close\r\n\r\n<p>weapon</p>");
                    socket->disconnectFromHost();
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
        QList<QUrl> external;
        auto backends = createEmbeddedBrowserBackends(testNavigationPolicy(&external));
        QVERIFY(backends.tabs->ensureWindow());
        QWidget *window = nullptr;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollTabbedBrowser") window = candidate;
        QVERIFY(window);
        struct BlockNetwork final : QWebEngineUrlRequestInterceptor {
            void interceptRequest(QWebEngineUrlRequestInfo &info) override {
                if (info.requestUrl().host() != "127.0.0.1") info.block(true);
            }
        } interceptor;
        window->findChild<QWebEngineView *>()->page()->profile()->setUrlRequestInterceptor(&interceptor);
        backends.tabs->openTab(QUrl("https://godroll.tv/my-inventory?source=app"), true);
        for (int hash : {111, 222, 333})
            backends.tabs->openTab(QUrl(QString("https://godroll.tv/%1").arg(hash)), false);
        auto *tabs = window->findChild<QTabBar *>("browserTabs");
        auto *stack = window->findChild<QStackedWidget *>();
        QWebEngineView *clickedView = nullptr;
        for (auto *view : window->findChildren<QWebEngineView *>())
            if (view->property("weaponIdentity").toString() == "111") clickedView = view;
        QVERIFY(clickedView);
        const QUrl clickedUrl(QString("http://127.0.0.1:%1/111/test-roll?source=app").arg(server.serverPort()));
        clickedView->setUrl(clickedUrl);
        QTRY_COMPARE(clickedView->url(), clickedUrl);
        QTRY_VERIFY(clickedView->property("tabHasDocument").toBool());
        const auto openMenu = [&](int index) {
            QContextMenuEvent event(QContextMenuEvent::Mouse, tabs->tabRect(index).center(), QPoint(20, 20));
            QApplication::sendEvent(tabs, &event);
            return window->findChild<QMenu *>("browserTabContextMenu");
        };
        auto *menu = openMenu(1);
        QVERIFY(menu);
        QCOMPARE(tabs->currentIndex(), 3); // Right-click must not select the target.
        menu->findChild<QAction *>("openPageInDefaultBrowser")->trigger();
        QCOMPARE(external, QList<QUrl>{clickedUrl});
        tabs->moveTab(1, 2); // The menu must follow the view, not the old index.
        menu->findChild<QAction *>("closeRightContextTabs")->trigger();
        QCOMPARE(tabs->count(), 3);
        QCOMPARE(stack->currentWidget(), clickedView);
        menu->findChild<QAction *>("closeOtherContextTabs")->trigger();
        QCOMPARE(tabs->count(), 2);
        QVERIFY(tabs->tabData(0).toBool());
        QCOMPARE(stack->currentWidget(), clickedView);
        delete menu;
        menu = openMenu(0);
        QVERIFY(menu);
        menu->findChild<QAction *>("closeContextTab")->trigger();
        QCOMPARE(tabs->count(), 1);
        QVERIFY(!tabs->tabData(0).toBool());
        QCOMPARE(stack->currentWidget(), clickedView);
        delete menu;
    }

    void weaponTabsReuseHashIgnoringUrlDetails() {
        QCOMPARE(browserWeaponIdentity(QUrl("https://godroll.tv/4276696963/last-man-standing/roll?q=test#details")), QString("4276696963"));
        QCOMPARE(browserWeaponIdentity(QUrl("https://godroll.tv/navigate/4276696963?source=app")), QString("4276696963"));
        QVERIFY(browserWeaponIdentity(QUrl("https://other.test/4276696963")).isEmpty());
        QVERIFY(browserWeaponIdentity(QUrl("https://godroll.tv/my-inventory")).isEmpty());
        QVERIFY(browserWeaponIdentity(QUrl("https://godroll.tv/42766969630")).isEmpty());
        struct BlockNetwork final : QWebEngineUrlRequestInterceptor {
            void interceptRequest(QWebEngineUrlRequestInfo &info) override { info.block(true); }
        } interceptor;
        auto backends = createEmbeddedBrowserBackends(testNavigationPolicy());
        QVERIFY(backends.tabs->ensureWindow());
        QWidget *window = nullptr;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollTabbedBrowser") window = candidate;
        QVERIFY(window);
        window->findChild<QWebEngineView *>()->page()->profile()->setUrlRequestInterceptor(&interceptor);
        auto *tabs = window->findChild<QTabBar *>("browserTabs");
        backends.tabs->openTab(QUrl("https://godroll.tv/4276696963/last-man-standing/roll-a?source=app"), false);
        auto *originalPage = window->findChild<QStackedWidget *>()->currentWidget();
        backends.tabs->openTab(QUrl("https://godroll.tv/123/other-weapon"), false);
        QCOMPARE(tabs->count(), 2);
        backends.tabs->openTab(QUrl("https://godroll.tv/4276696963/changed-slug/roll-b?q=anything#details"), false);
        QCOMPARE(tabs->count(), 2);
        QCOMPARE(tabs->currentIndex(), 0);
        QCOMPARE(window->findChild<QStackedWidget *>()->currentWidget(), originalPage);
        const QUrl godrollUrl("https://godroll.tv/4276696963/godroll?source=app");
        backends.tabs->openTab(godrollUrl, false);
        QCOMPARE(tabs->count(), 2);
        QCOMPARE(window->findChild<QStackedWidget *>()->currentWidget(), originalPage);
        QCOMPARE(backends.tabs->requestedUrl(), godrollUrl);
        qobject_cast<QAbstractButton *>(tabs->tabButton(0, QTabBar::RightSide))->click();
        backends.tabs->openTab(QUrl("https://godroll.tv/4276696963"), false);
        QCOMPARE(tabs->count(), 2);
        QCOMPARE(tabs->currentIndex(), 1);
        backends.tabs->openTab(QUrl("https://godroll.tv/4276696963"), false, true);
        QCOMPARE(tabs->count(), 3);
        QCOMPARE(tabs->currentIndex(), 2);
    }

    void stoppingInitialTabLoadClearsSpinnerAndAllowsReload() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        bool serve = false;
        int requests = 0;
        connect(&server, &QTcpServer::newConnection, &server, [&]() {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [&, socket]() {
                    socket->readAll();
                    ++requests;
                    if (serve) {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 13\r\nConnection: close\r\n\r\n<p>weapon</p>");
                        socket->disconnectFromHost();
                    }
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
        auto backends = createEmbeddedBrowserBackends(testNavigationPolicy());
        QVERIFY(backends.tabs->ensureWindow());
        QWidget *window = nullptr;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollTabbedBrowser") window = candidate;
        QVERIFY(window);
        const QUrl url(QString("http://127.0.0.1:%1/weapon").arg(server.serverPort()));
        backends.tabs->openTab(url, false);
        auto *view = window->findChild<QWebEngineView *>();
        auto *stack = window->findChild<QStackedWidget *>();
        QTRY_VERIFY(requests > 0);
        QCOMPARE(stack->currentWidget()->objectName(), QString("browserInitialLoading"));
        view->page()->action(QWebEnginePage::Stop)->trigger();
        QTRY_VERIFY(!backends.tabs->isLoading());
        QVERIFY(view->page()->action(QWebEnginePage::Reload)->isEnabled());
        QVERIFY(stack->currentWidget()->objectName() != "browserInitialLoading");
        serve = true;
        view->page()->action(QWebEnginePage::Reload)->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(view->property("tabHasDocument").toBool(), 10000);
        QCOMPARE(stack->currentWidget(), view);
        QVERIFY(requests >= 2);
    }

    void pageColorIsReadOnlyForGodrollAndTracksTheme() {
        QVERIFY(canReadBrowserPageColor(QUrl("https://godroll.tv/my-inventory")));
        for (const auto &url : {"http://godroll.tv/", "https://godroll.tv.evil.test/", "https://other.test/", "https://godroll.tv:444/"})
            QVERIFY(!canReadBrowserPageColor(QUrl(url)));
        struct BlockNetwork final : QWebEngineUrlRequestInterceptor {
            void interceptRequest(QWebEngineUrlRequestInfo &info) override {
                if (info.requestUrl().scheme().startsWith("http")) info.block(true);
            }
        } interceptor;
        QWebEngineProfile profile;
        profile.setUrlRequestInterceptor(&interceptor);
        QWebEnginePage page(&profile);
        page.settings()->setAttribute(QWebEngineSettings::AutoLoadIconsForPage, false);
        QSignalSpy loaded(&page, &QWebEnginePage::loadFinished);
        page.setHtml("<html style='background:#101010'><body style='background:rgb(18,24,30)'>Theme test</body></html>", QUrl("https://godroll.tv/"));
        QTRY_VERIFY_WITH_TIMEOUT(!loaded.isEmpty(), 10000);
        QVERIFY(loaded.last().first().toBool());
        const auto evaluate = [&](const QString &script) {
            auto result = QSharedPointer<QPair<bool, QVariant>>::create(false, QVariant());
            page.runJavaScript(script, [result](const QVariant &value) { result->first = true; result->second = value; });
            QElapsedTimer timeout; timeout.start();
            while (!result->first && timeout.elapsed() < 5000) QTest::qWait(10);
            return result->second;
        };
        QCOMPARE(browserPageColorResult(evaluate(browserPageColorScript())), QColor(18, 24, 30));
        const auto readTheme = [&]() {
            return browserPageColorResult(evaluate(browserThemeAndPageColorScript()).toMap().value("theme"));
        };
        QVERIFY(!readTheme().isValid()); // A route's body color alone is not a theme preference.
        evaluate("document.documentElement.dataset.theme='warp'; document.documentElement.style.setProperty('--color-bg-rgb','12, 11, 21')");
        const QColor theme = readTheme();
        QCOMPARE(theme, QColor("#0c0b15"));
        BrowserThemeBackground firstRun;
        firstRun.remember(theme);
        BrowserThemeBackground nextRun;
        QCOMPARE(nextRun.color(), theme);
        QVERIFY(!nextRun.remember(QColor()));
        QCOMPARE(BrowserThemeBackground().color(), theme);
        {
            browserThemeBackground().remember(theme);
            auto backends = createEmbeddedBrowserBackends(testNavigationPolicy());
            QVERIFY(backends.tabs->ensureWindow());
            QWidget *window = nullptr;
            for (auto *candidate : QApplication::topLevelWidgets())
                if (candidate->objectName() == "godrollTabbedBrowser") window = candidate;
            QVERIFY(window);
            window->findChild<QWebEngineView *>()->page()->profile()->setUrlRequestInterceptor(&interceptor);
            backends.tabs->openTab(QUrl("https://godroll.tv/123"), false);
            backends.tabs->openTab(QUrl("https://godroll.tv/456"), false);
            const auto views = window->findChildren<QWebEngineView *>();
            QVERIFY(views.size() >= 2);
            for (auto *view : views) QCOMPARE(view->page()->backgroundColor(), theme);
            QVERIFY(window->findChild<QWidget *>("browserInitialLoading")->styleSheet().contains(theme.name()));
        }
        evaluate("document.body.style.backgroundColor = 'rgb(32,40,48)'");
        QCOMPARE(browserPageColorResult(evaluate(browserPageColorScript())), QColor(32, 40, 48));
        evaluate("document.body.style.backgroundColor = 'transparent'");
        QCOMPARE(browserPageColorResult(evaluate(browserPageColorScript())), QColor(16, 16, 16));
        evaluate("document.documentElement.style.backgroundColor = 'transparent'");
        QVERIFY(!browserPageColorResult(evaluate(browserPageColorScript())).isValid());
        loaded.clear();
        page.setHtml("<body style='background:red'>External</body>", QUrl("https://other.test/"));
        QTRY_VERIFY_WITH_TIMEOUT(!loaded.isEmpty(), 10000);
        QVERIFY(!browserPageColorResult(evaluate(browserPageColorScript())).isValid());
    }

    void inventoryNavigationStaysPinned() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&]() {
            while (server.hasPendingConnections()) {
                auto *socket = server.nextPendingConnection();
                connect(socket, &QTcpSocket::readyRead, socket, [socket]() {
                    socket->readAll();
                    const QByteArray body(R"HTML(<title>Inventory</title><a id='leave' href='/weapon'>Weapon</a>
                        <script>window.next = {router: {push(url) {
                            history.pushState({}, '', url);
                            document.title = 'Replaced source page';
                        }}};</script>)HTML");
                    socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                    socket->disconnectFromHost();
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
        const QUrl home(QString("http://127.0.0.1:%1/my-inventory").arg(server.serverPort()));
        auto policy = testNavigationPolicy();
        policy.inventoryOrigin = home.resolved(QUrl("/"));
        auto backends = createEmbeddedBrowserBackends(policy);
        backends.tabs->openTab(home, false);
        QVERIFY(backends.tabs->inventoryTabActive());
        QWidget *window = nullptr;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollTabbedBrowser") window = candidate;
        QVERIFY(window);
        auto *tabs = window->findChild<QTabBar *>("browserTabs");
        auto *inventory = window->findChild<QWebEngineView *>();
        QVERIFY(tabs && inventory);
        QTRY_COMPARE(inventory->title(), QString("Inventory"));
        inventory->page()->runJavaScript("document.getElementById('leave').click()");
        QTRY_COMPARE(tabs->count(), 2);
        QCOMPARE(inventory->url(), home);
        inventory->page()->runJavaScript("history.pushState({}, '', '/router-destination')");
        QTRY_COMPARE(tabs->count(), 3);
        QCOMPARE(inventory->url(), home);
        inventory->setUrl(home.resolved(QUrl("/full-navigation")));
        QTRY_COMPARE(tabs->count(), 4);
        QCOMPARE(inventory->url(), home);
        inventory->page()->runJavaScript("history.replaceState({}, '', '/my-inventory?filter=solar')");
        QTRY_COMPARE(inventory->url().query(), QString("filter=solar"));
        QCOMPARE(tabs->count(), 4);

        QWebEngineView *weapon = nullptr;
        for (auto *view : window->findChildren<QWebEngineView *>())
            if (view->property("tabRequestedUrl").toUrl().path() == "/weapon") weapon = view;
        QVERIFY(weapon);
        QTRY_COMPARE(weapon->title(), QString("Inventory"));
        tabs->setCurrentIndex(1);
        weapon->page()->runJavaScript("window.open('/my-inventory', '_blank')");
        QTRY_COMPARE(tabs->currentIndex(), 0);
        QCOMPARE(inventory->url().query(), QString("filter=solar"));
        QCOMPARE(tabs->count(), 4);

        const QList<QPair<QString, QString>> searches = {
            {"history.pushState({}, '', '%1')", "/my-inventory/456"},
            {"location.assign('%1')", "/my-inventory/789"},
            {"next.router.push('%1')", "/my-inventory/4276696963"},
            {"next.router.push('%1')", "/my-inventory/12345"}
        };
        for (const auto &[script, path] : searches) {
            tabs->setCurrentIndex(1);
            weapon->page()->runJavaScript(script.arg(path));
            QTRY_COMPARE(tabs->currentIndex(), 0);
            QTRY_COMPARE(inventory->url(), home.resolved(QUrl(path)));
            QCOMPARE(tabs->count(), 4);
            QCOMPARE(weapon->url().path(), QString("/weapon"));
            QCOMPARE(weapon->title(), QString("Inventory"));
        }
        tabs->setCurrentIndex(1);
        QPointer<QWebEngineView> source(weapon);
        weapon->page()->runJavaScript("next.router.push('/my-inventory')");
        QTRY_COMPARE(tabs->count(), 3);
        QTRY_VERIFY(!source);
        QCOMPARE(tabs->currentIndex(), 0);
        QCOMPARE(inventory->url().path(), QString("/my-inventory/12345"));
    }




    void warmupPageIsNotInBrowserHistory() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&]() {
            while (server.hasPendingConnections()) {
                auto *socket = server.nextPendingConnection();
                connect(socket, &QTcpSocket::readyRead, socket, [socket]() {
                    socket->readAll();
                    socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 13\r\nConnection: close\r\n\r\n<p>inside</p>");
                    socket->disconnectFromHost();
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
        auto backend = createEmbeddedBrowserBackend(testNavigationPolicy());
        QVERIFY(backend->ensureWindow());
        QWebEngineView *view = nullptr;
        for (auto *window : QApplication::topLevelWidgets())
            if (window->objectName() == "godrollEmbeddedBrowser") view = window->findChild<QWebEngineView *>();
        QVERIFY(view);
        backend->navigate(QUrl("about:blank"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend->isLoading(), 10000);
        const QUrl first(QString("http://127.0.0.1:%1/first").arg(server.serverPort()));
        const QUrl second(QString("http://127.0.0.1:%1/second").arg(server.serverPort()));
        backend->navigate(first);
        QTRY_VERIFY_WITH_TIMEOUT(!backend->isLoading() && view->url() == first, 10000);
        QVERIFY(!view->history()->canGoBack());
        backend->navigate(second);
        QTRY_VERIFY_WITH_TIMEOUT(!backend->isLoading() && view->url() == second, 10000);
        QVERIFY(view->history()->canGoBack());
        view->back();
        QTRY_VERIFY_WITH_TIMEOUT(!backend->isLoading() && view->url() == first, 10000);
        QVERIFY(!view->history()->canGoBack());
        QVERIFY(!backend->isVisible());
    }
    void restoredBoundsRemainInsideAnAvailableScreen() {
        const QList<QRect> screens{QRect(0, 0, 1920, 1040), QRect(-1600, 40, 1600, 860)};
        const QRect alreadyInside(120, 90, 960, 640);
        QCOMPARE(BrowserResize::constrainedBounds(alreadyInside, screens), alreadyInside);
        for (const QRect &bounds : {QRect(1700, 900, 960, 640), QRect(-1800, -200, 960, 640),
                                   QRect(6000, 4000, 960, 640), QRect(-7000, -4000, 960, 640),
                                   QRect(-200, 100, 960, 640), QRect(0, 0, 4000, 3000)}) {
            const auto result = BrowserResize::constrainedBounds(bounds, screens);
            if (screens[0].intersects(bounds) || screens[1].intersects(bounds))
                QCOMPARE(result, bounds);
            else
                QVERIFY(screens[0].contains(result) || screens[1].contains(result));
            QVERIFY(result.width() <= bounds.width());
            QVERIFY(result.height() <= bounds.height());
        }
        QCOMPARE(BrowserResize::constrainedBounds(QRect(1700, 900, 960, 640), screens), QRect(1700, 900, 960, 640));
        QCOMPARE(BrowserResize::constrainedBounds(QRect(-1500, 80, 800, 600), screens), QRect(-1500, 80, 800, 600));
        const QList<QRect> oneScreen{QRect(0, 30, 1280, 690)};
        QVERIFY(oneScreen[0].contains(BrowserResize::constrainedBounds(QRect(-2500, 80, 1600, 900), oneScreen)));
        const QRect onePixelVisible(1279, 40, 960, 640);
        QCOMPARE(BrowserResize::constrainedBounds(onePixelVisible, oneScreen), onePixelVisible);
        QCOMPARE(BrowserResize::constrainedBounds(alreadyInside, {}), alreadyInside);
    }




    void init() {
        const QSet<QByteArray> customWindowTests = {
            "restoredWindowHasEightResizeTargetsAndNativeFrame"
        };
        if (!CustomBrowserWindowEnabled && customWindowTests.contains(QTest::currentTestFunction()))
            QSKIP("Custom browser chrome is disabled by the source constant.");
        qputenv("GODROLL_BROWSER_CUSTOM_WINDOW", "1");
        LauncherSettings().remove("customBrowserWindow");
        LauncherSettings().remove("hideBrowserHeader");
        LauncherSettings().remove("browserWindowHorizontalMargin");
        LauncherSettings().remove("browserWindowVerticalMargin");
        LauncherSettings().remove("browserWindows");
        // Existing geometry fixtures describe edge-to-edge maximization.
        LauncherSettings().setValue("browserWindowMargin", 0);
        LauncherSettings().setValue("browserWindowOpacity", 100);
        const QSet<QByteArray> lifecycleTests = {
            "coldStartAndRepeatedOpenCloseReuseRenderer",
            "refreshShortcutsReloadWithExpectedCachePolicyAndPreserveTyping",
            "separateWindowsShareSessionButNotNavigationOrLifetime",
            "visibilityMotionReversesAndPreservesNormalBounds",
            "restoredWindowHasEightResizeTargetsAndNativeFrame"
        };
        if (qEnvironmentVariableIntValue("GODROLL_TEST_WINDOW_LIFECYCLE") != 1 &&
            lifecycleTests.contains(QTest::currentTestFunction()))
            QSKIP("Window open/close tests are opt-in (GODROLL_TEST_WINDOW_LIFECYCLE=1).");
    }



    void headerlessWorksWithBothWindowStyles() {
        for (bool custom : {false, true}) {
            LauncherSettings().setValue("customBrowserWindow", custom);
            LauncherSettings().setValue("hideBrowserHeader", true);
            auto backend = createEmbeddedBrowserBackend(testNavigationPolicy());
            QVERIFY(backend->ensureWindow());
            QWidget *window = nullptr;
            for (auto *candidate : QApplication::topLevelWidgets())
                if (candidate->objectName() == "godrollEmbeddedBrowser") window = candidate;
            QVERIFY(window);
            QVERIFY(window->windowFlags().testFlag(Qt::FramelessWindowHint));
            QCOMPARE(window->windowType(), Qt::Tool);
            QVERIFY(!window->windowFlags().testFlag(Qt::WindowStaysOnTopHint));
            auto *bar = window->findChild<QWidget *>("browserTitleBar");
            QVERIFY(bar && bar->isHidden());
            QVERIFY(window->findChild<QWidget *>("browserHeaderlessClose"));
            QVERIFY(!window->isVisible());
            LauncherSettings().setValue("hideBrowserHeader", false);
            QVERIFY(backend->recreateWindow());
            window = nullptr;
            for (auto *candidate : QApplication::topLevelWidgets())
                if (candidate->objectName() == "godrollEmbeddedBrowser") window = candidate;
            QVERIFY(window);
            QCOMPARE(window->windowFlags().testFlag(Qt::FramelessWindowHint), custom);
            QCOMPARE(window->windowType(), custom ? Qt::Tool : Qt::Window);
            QVERIFY(window->windowFlags().testFlag(Qt::WindowMinimizeButtonHint));
            QVERIFY(window->windowFlags().testFlag(Qt::WindowMaximizeButtonHint));
            QVERIFY(!window->windowFlags().testFlag(Qt::WindowStaysOnTopHint));
            QCOMPARE(window->findChild<QWidget *>("browserTitleBar")->isHidden(), !custom);
            QVERIFY(!window->findChild<QWidget *>("browserHeaderlessClose"));
            QCOMPARE(window->isMaximized(), !custom);
            QVERIFY(!window->isVisible());
            window->setWindowState(Qt::WindowNoState);
            LauncherSettings().setValue("hideBrowserHeader", true);
            QVERIFY(backend->recreateWindow());
            window = nullptr;
            for (auto *candidate : QApplication::topLevelWidgets())
                if (candidate->objectName() == "godrollEmbeddedBrowser") window = candidate;
            QVERIFY(window);
            QVERIFY(window->property("browserMarginMaximized").toBool());
            QCOMPARE(window->windowType(), Qt::Tool);
            QVERIFY(!window->isVisible());
            window->setWindowState(Qt::WindowNoState);
            window->setGeometry(50, 50, 640, 480);
            LauncherSettings().setValue("browserWindowOpacity", 75);
            backend->refreshAppearance();
            QVERIFY(window->property("browserMarginMaximized").toBool());
            QVERIFY(!window->isVisible());
            LauncherSettings().setValue("browserWindowMargin", 32);
            backend->refreshAppearance();
            if (custom) {
                QVERIFY(window->property("browserMarginMaximized").toBool());
                QCOMPARE(window->geometry(), window->screen()->geometry().adjusted(32, 32, -32, -32));
            } else {
                QVERIFY(window->property("browserMarginMaximized").toBool());
                QCOMPARE(window->geometry(), window->screen()->geometry());
            }
            LauncherSettings().setValue("browserWindowMargin", 0);
        }
    }

    void independentMarginsRespectMinimumWindowSize() {
        LauncherSettings().setValue("customBrowserWindow", true);
        LauncherSettings().setValue("hideBrowserHeader", true);
        LauncherSettings().setValue("browserWindowHorizontalMargin", 0);
        LauncherSettings().setValue("browserWindowVerticalMargin", 25);
        auto backend = createEmbeddedBrowserBackend(testNavigationPolicy());
        QVERIFY(backend->ensureWindow());
        QWidget *window = nullptr;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollEmbeddedBrowser") window = candidate;
        QVERIFY(window);
        backend->refreshAppearance();
        QCOMPARE(window->minimumSize(), QSize(500, 500));
        QVERIFY(window->property("browserMarginMaximized").toBool());
        const auto screenBounds = window->screen()->geometry();
        QCOMPARE(window->geometry(), screenBounds.adjusted(0, qMin(25, qMax(0, (screenBounds.height() - 500) / 2)),
                                                          0, -qMin(25, qMax(0, (screenBounds.height() - 500) / 2))));
        LauncherSettings().setValue("browserWindowHorizontalMargin", 2147483647);
        LauncherSettings().setValue("browserWindowVerticalMargin", 2147483647);
        backend->refreshAppearance();
        QVERIFY(window->width() >= 500);
        QVERIFY(window->height() >= 500);
        QVERIFY(window->width() <= 501);
        QVERIFY(window->height() <= 501);
        LauncherSettings().setValue("browserWindowHorizontalMargin", 0);
        LauncherSettings().setValue("browserWindowVerticalMargin", 0);
        backend->refreshAppearance();
        QCoreApplication::processEvents();
        QVERIFY(window->property("browserMarginMaximized").toBool());
        QVERIFY(!window->isMaximized());
        QCOMPARE(window->geometry(), screenBounds);
        QVERIFY(!window->isVisible());
    }


    void explicitCloseDismissesLauncherPreviewAcrossRecreation() {
        auto backend = createEmbeddedBrowserBackend(testNavigationPolicy());
        QVERIFY(backend->ensureWindow());
        auto findWindow = []() -> QWidget * {
            for (auto *window : QApplication::topLevelWidgets())
                if (window->objectName() == "godrollEmbeddedBrowser") return window;
            return nullptr;
        };
        auto *window = findWindow();
        QVERIFY(window);
        QVERIFY(!window->property("launcherPreviewDismissed").toBool());
        backend->closeWindow();
        QVERIFY(!window->property("launcherPreviewDismissed").toBool());
        QCloseEvent close;
        QApplication::sendEvent(window, &close);
        QVERIFY(window->property("launcherPreviewDismissed").toBool());
        QVERIFY(!backend->showExistingToolWindowWithoutActivation());
        QVERIFY(backend->recreateWindow());
        QVERIFY(findWindow()->property("launcherPreviewDismissed").toBool());
        QVERIFY(!backend->showExistingToolWindowWithoutActivation());
        QVERIFY(!backend->isVisible());
    }

    void styleRecreationKeepsProfileAndHiddenState() {
        auto backend = createEmbeddedBrowserBackend(testNavigationPolicy());
        QVERIFY(backend->ensureWindow());
        const auto findWindow = []() -> QWidget * {
            for (auto *window : QApplication::topLevelWidgets())
                if (window->objectName() == "godrollEmbeddedBrowser") return window;
            return nullptr;
        };
        auto *window = findWindow();
        QVERIFY(window);
        auto *view = window->findChild<QWebEngineView *>();
        QVERIFY(view);
        auto *profile = view->page()->profile();
        QPointer<QWidget> oldWindow(window);
        LauncherSettings().setValue("customBrowserWindow", false);
        QVERIFY(backend->recreateWindow());
        QVERIFY(oldWindow.isNull());
        window = findWindow();
        QVERIFY(window);
        QVERIFY(!window->isVisible());
        QVERIFY(!window->windowFlags().testFlag(Qt::FramelessWindowHint));
        QCOMPARE(window->findChild<QWebEngineView *>()->page()->profile(), profile);
        LauncherSettings().setValue("customBrowserWindow", true);
        QVERIFY(backend->recreateWindow());
        window = findWindow();
        QVERIFY(window);
        QVERIFY(!window->isVisible());
        QVERIFY(window->windowFlags().testFlag(Qt::FramelessWindowHint));
        QCOMPARE(window->findChild<QWebEngineView *>()->page()->profile(), profile);
    }

    void customTabsUseUpperMarginWithoutLeavingScreen() {
        LauncherSettings().setValue("customBrowserWindow", true);
        LauncherSettings().setValue("hideBrowserHeader", true);
        LauncherSettings().setValue("browserWindowHorizontalMargin", 24);
        auto backends = createEmbeddedBrowserBackends(testNavigationPolicy());
        QVERIFY(backends.tabs->ensureWindow());
        QWidget *window = nullptr;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollTabbedBrowser") window = candidate;
        QVERIFY(window);
        auto *strip = window->findChild<QWidget *>("browserTabStrip");
        QVERIFY(strip);
        const int tabHeight = strip->sizeHint().height();
        QVERIFY(tabHeight > 0);
        for (const int margin : {64, 16, 0}) {
            LauncherSettings().setValue("browserWindowVerticalMargin", margin);
            backends.tabs->refreshAppearance();
            const QRect screen = window->screen()->geometry();
            QCOMPARE(window->geometry(), screen.adjusted(24, qMax(0, margin - tabHeight / 2), -24, -margin));
            QVERIFY(screen.contains(window->geometry()));
            QVERIFY(!window->isVisible());
        }
    }








    void visibilityAnimationDoesNotChangeHiddenWindowGeometry() {
        auto backend = createEmbeddedBrowserBackend(testNavigationPolicy());
        QVERIFY(backend->ensureWindow());
        QWidget *window = nullptr;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollEmbeddedBrowser") window = candidate;
        QVERIFY(window);
        window->setGeometry(120, 90, 960, 640);
        const auto bounds = window->geometry();
        auto *motion = window->findChild<QVariantAnimation *>("browserVisibilityAnimation");
        QVERIFY(motion);
        motion->setStartValue(1.0);
        motion->setEndValue(0.0);
        motion->setDuration(110);
        motion->start();
        for (int ms : {0, 25, 50, 75}) {
            motion->setCurrentTime(ms);
            QCOMPARE(window->geometry(), bounds);
            // Simulate delayed platform geometry notifications, not user input.
            QResizeEvent resize(bounds.size(), bounds.size());
            QApplication::sendEvent(window, &resize);
            QWindowStateChangeEvent state(Qt::WindowNoState);
            QApplication::sendEvent(window, &state);
            QCOMPARE(motion->state(), QAbstractAnimation::Running);
        }
        motion->setCurrentTime(110);
        QCOMPARE(window->geometry(), bounds);
        QVERIFY(!window->isVisible());
    }



    void firstDoubleClickRestoreUsesFallbackAndInterruptedResizeSettles() {
        auto backend = createEmbeddedBrowserBackend(testNavigationPolicy());
        QVERIFY(backend->ensureWindow());
        QWidget *window = nullptr;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollEmbeddedBrowser") window = candidate;
        QVERIFY(window);
        const QRect fallback = BrowserResize::defaultRestoredBounds(window->screen()->geometry());
        QCOMPARE(window->geometry(), fallback);
        // Hidden warm-up/layout sizes are not a saved normal window size.
        window->resize(560, 360);
        QResizeEvent resize(window->size(), fallback.size());
        QApplication::sendEvent(window, &resize);
        window->setWindowState(Qt::WindowMaximized);
        window->setProperty("testAnimateHiddenMaximize", true);
        auto *bar = window->findChild<QWidget *>("browserTitleBar");
        auto *motion = window->findChild<QVariantAnimation *>("browserMaximizeAnimation");
        auto *deadline = window->findChild<QTimer *>("browserMaximizeDeadline");
        QVERIFY(bar && motion && deadline);
        QMouseEvent doubleClick(QEvent::MouseButtonDblClick, QPointF(200, 16), QPointF(200, 16),
                                Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(bar, &doubleClick);
        motion->setCurrentTime(60);
        QVERIFY(!window->findChild<QWidget *>("browserMaximizeOverlay"));
        motion->setCurrentTime(motion->duration());
        QCOMPARE(window->geometry(), fallback);
        QCOMPARE(window->windowOpacity(), 1.0);
        QVERIFY(!deadline->isActive());
        QVERIFY(!window->isMaximized());
        QVERIFY(!window->testAttribute(Qt::WA_TransparentForMouseEvents));
        auto *maximize = window->findChild<QAbstractButton *>("browserMaximize");
        maximize->click();
        motion->setCurrentTime(60);
        // Simulate an interrupted animation that never emits finished.
        motion->stop();
        QVERIFY(deadline->isActive());
        QTRY_VERIFY_WITH_TIMEOUT(!deadline->isActive(), 1000);
        QVERIFY(window->property("browserMarginMaximized").toBool());
        QCOMPARE(window->windowOpacity(), 1.0);
        QVERIFY(!window->property("browserMaximizeTarget").isValid());
        QVERIFY(!window->isVisible());
    }

    void normalRestoreGeometryPersistsAcrossBrowserInstances() {
        const QString key = "browserWindows/godrollEmbeddedBrowser/normalGeometry";
        auto backend = createEmbeddedBrowserBackend(testNavigationPolicy());
        QVERIFY(backend->ensureWindow());
        auto findWindow = []() -> QWidget * {
            for (auto *candidate : QApplication::topLevelWidgets())
                if (candidate->objectName() == "godrollEmbeddedBrowser") return candidate;
            return nullptr;
        };
        auto *window = findWindow();
        QVERIFY(window);
        const QRect fallback = BrowserResize::defaultRestoredBounds(window->screen()->geometry());
        QVERIFY(!LauncherSettings().contains(key));
        window->setWindowState(Qt::WindowMaximized);
        auto *bar = window->findChild<QWidget *>("browserTitleBar");
        QVERIFY(bar);
        QMouseEvent doubleClick(QEvent::MouseButtonDblClick, QPointF(200, 16), QPointF(200, 16),
                                Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(bar, &doubleClick);
        QCOMPARE(window->geometry(), fallback);
        QCOMPARE(LauncherSettings().value(key).toRect(), fallback);
        QVERIFY(!window->isVisible());
        backend.reset();
        backend = createEmbeddedBrowserBackend(testNavigationPolicy());
        QVERIFY(backend->ensureWindow());
        window = findWindow();
        QVERIFY(window);
        QCOMPARE(window->geometry(), fallback);
        const QRect chosen(60, 60, 640, 500);
        window->setGeometry(chosen);
        auto *maximize = window->findChild<QAbstractButton *>("browserMaximize");
        QVERIFY(maximize);
        maximize->click();
        QCOMPARE(LauncherSettings().value(key).toRect(), chosen);
        maximize->click();
        QCOMPARE(window->geometry(), chosen);
        QVERIFY(!window->isVisible());
        backend.reset();
        backend = createEmbeddedBrowserBackend(testNavigationPolicy());
        QVERIFY(backend->ensureWindow());
        window = findWindow();
        QVERIFY(window);
        QCOMPARE(window->geometry(), chosen);
        QVERIFY(!LauncherSettings().contains("browserWindows/godrollInventoryBrowser/normalGeometry"));
    }


    void internalNavigationOnlyAllowsGodrollAndAuthenticationRoutes() {
        QVERIFY(isInternalBrowserUrl(QUrl("https://godroll.tv/my-inventory?source=app")));
        QVERIFY(isInternalBrowserUrl(QUrl("https://godroll.tv:443/weapon/1")));
        QVERIFY(isInternalBrowserUrl(QUrl("about:blank")));
        QVERIFY(isInternalBrowserUrl(QUrl("https://www.bungie.net/en/OAuth/Authorize?client_id=123&response_type=code")));
        QVERIFY(isInternalBrowserUrl(QUrl("https://www.bungie.net:443/en/User/SignIn")));
        QVERIFY(isInternalBrowserUrl(QUrl("https://bungie.net/")));
        for (const auto &url : {"https://ca.account.sony.com/api/authz/v3/oauth/authorize",
                 "https://my.account.sony.com/sonyacct/signin/",
                 "https://id.sonyentertainmentnetwork.com/signin/",
                 "https://login.live.com/oauth20_authorize.srf",
                 "https://account.live.com/identity/confirm",
                 "https://steamcommunity.com/openid/login", "https://steamcommunity.com/login/home/",
                 "https://id.twitch.tv/oauth2/authorize", "https://www.twitch.tv/login",
                 "https://passport.twitch.tv/login", "https://www.epicgames.com/id/authorize",
                 "https://www.epicgames.com/id/login", "https://accounts.epicgames.com/id/login"}) {
            const QUrl allowed(url);
            QVERIFY2(isInternalBrowserUrl(allowed), url);
            QUrl invalid = allowed;
            invalid.setHost(allowed.host() + ".example.com");
            QVERIFY(!isInternalBrowserUrl(invalid));
            invalid = allowed;
            invalid.setScheme("http");
            QVERIFY(!isInternalBrowserUrl(invalid));
            invalid = allowed;
            invalid.setPort(8443);
            QVERIFY(!isInternalBrowserUrl(invalid));
            invalid = allowed;
            invalid.setUserName("user");
            QVERIFY(!isInternalBrowserUrl(invalid));
        }
        for (const auto &url : {"https://steamcommunity.com/market/", "https://steamcommunity.com/openid-evil",
                 "https://steamcommunity.com/login/../market", "https://www.epicgames.com/store/",
                 "https://www.epicgames.com/identity", "https://www.twitch.tv/channel",
                 "https://example.com/?redirect_uri=https://login.live.com/"})
            QVERIFY2(!isInternalBrowserUrl(QUrl(url)), url);
        for (const auto &url : {"https://example.com/", "https://godroll.tv.example.com/",
                 "https://login.godroll.tv/", "http://godroll.tv/", "https://godroll.tv:8443/",
                 "https://user@godroll.tv/", "https://www.bungie.net.example.com/en/OAuth/Authorize",
                 "https://fakebungie.net/", "https://login.bungie.net/", "http://www.bungie.net/",
                 "https://www.bungie.net:8443/", "https://user@www.bungie.net/",
                 "https://www.bungie.net@example.com/", "https://example.com/?next=https://www.bungie.net/",
                 "file:///secret", "javascript:alert(1)", "data:text/html,test"})
            QVERIFY2(!isInternalBrowserUrl(QUrl(url)), url);
    }


    void externalRoutingDisabledKeepsWebRedirectsInside() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&]() {
            while (server.hasPendingConnections()) {
                auto *socket = server.nextPendingConnection();
                connect(socket, &QTcpSocket::readyRead, socket, [socket]() {
                    const auto request = socket->readAll();
                    if (request.contains("GET /redirect "))
                        socket->write("HTTP/1.1 302 Found\r\nLocation: /destination\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    else
                        socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 13\r\nConnection: close\r\n\r\n<p>inside</p>");
                    socket->disconnectFromHost();
                });
            }
        });
        QList<QUrl> external;
        BrowserNavigationPolicy policy;
        QVERIFY(!policy.routeExternalLinks);
        policy.isInternal = [](const QUrl &url) { return url == QUrl("about:blank"); };
        policy.openExternal = [&](const QUrl &url) { external.append(url); return true; };
        auto backend = createEmbeddedBrowserBackend(policy);
        QVERIFY(backend->ensureWindow());
        const QString base = QString("http://127.0.0.1:%1").arg(server.serverPort());
        backend->navigate(QUrl(base + "/redirect"));
        QTRY_COMPARE_WITH_TIMEOUT(backend->currentUrl(), QUrl(base + "/destination"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!backend->isLoading(), 10000);
        QVERIFY(external.isEmpty());
        QVERIFY(!backend->isVisible());
    }

    void externalLinksRedirectsAndPopupsLeaveHiddenPageIntact() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QUrl externalUrl("https://outside.example/weapon");
        connect(&server, &QTcpServer::newConnection, &server, [&]() {
            while (server.hasPendingConnections()) {
                auto *socket = server.nextPendingConnection();
                connect(socket, &QTcpSocket::readyRead, socket, [socket]() {
                    const auto request = socket->readAll();
                    if (request.contains("/redirect")) {
                        socket->write("HTTP/1.1 302 Found\r\nLocation: https://outside.example/weapon\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    } else {
                        const QByteArray body("<!doctype html><title>My Inventory | Godroll.tv</title><a id='outside' href='https://outside.example/weapon'>Outside</a>");
                        socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: " +
                            QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                    }
                    socket->disconnectFromHost();
                });
            }
        });
        QList<QUrl> external;
        auto backend = createEmbeddedBrowserBackend(testNavigationPolicy(&external));
        QVERIFY(backend->ensureWindow());
        QWidget *window = nullptr;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollEmbeddedBrowser") window = candidate;
        QVERIFY(window);
        auto *view = window->findChild<QWebEngineView *>();
        auto *stack = window->findChild<QStackedWidget *>();
        const QString base = QString("http://127.0.0.1:%1").arg(server.serverPort());
        backend->navigate(QUrl(base + "/ready"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend->isLoading(), 10000);
        auto *label = window->findChild<QLabel *>("browserBrandText");
        QTRY_COMPARE(label->accessibleName(), QString("My Inventory | Godroll.tv"));
        view->page()->runJavaScript("document.title = 'Red Tape | Godroll.tv'");
        QTRY_COMPARE(label->accessibleName(), QString("Red Tape | Godroll.tv"));
        view->page()->runJavaScript("document.getElementById('outside').click()");
        QTRY_COMPARE(external.size(), 1);
        QTRY_VERIFY(!backend->isLoading());
        QCOMPARE(external.last(), externalUrl);
        QCOMPARE(backend->currentUrl(), QUrl(base + "/ready"));
        QCOMPARE(stack->currentWidget(), view);
        backend->navigate(QUrl(base + "/redirect"));
        QTRY_COMPARE(external.size(), 2);
        QTRY_VERIFY(!backend->isLoading());
        QCOMPARE(stack->currentWidget(), view);
        QCOMPARE(backend->currentUrl(), QUrl(base + "/ready"));
        view->settings()->setAttribute(QWebEngineSettings::JavascriptCanOpenWindows, true);
        view->page()->runJavaScript("window.open('https://outside.example/weapon', '_blank')");
        QTRY_COMPARE(external.size(), 3);
        QTRY_COMPARE(window->findChildren<QWebEngineView *>().size(), 1);
        QCOMPARE(stack->currentWidget(), view);
        QVERIFY(!window->isVisible());
        QVERIFY(!backend->isVisible());
    }



    void coldStartAndRepeatedOpenCloseReuseRenderer() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        int requests = 0;
        connect(&server, &QTcpServer::newConnection, &server, [&]() {
            while (server.hasPendingConnections()) {
                auto *socket = server.nextPendingConnection();
                connect(socket, &QTcpSocket::readyRead, socket, [&, socket]() {
                    const auto request = socket->readAll();
                    if (request.startsWith("GET /ready ")) ++requests;
                    const QByteArray body("<!doctype html><title>Browser startup test</title><p>Ready</p>");
                    socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: " +
                                  QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                    socket->disconnectFromHost();
                });
            }
        });
        QElapsedTimer elapsed;
        elapsed.start();
        qint64 lastTick = 0;
        qint64 longestGap = 0;
        QTimer heartbeat;
        connect(&heartbeat, &QTimer::timeout, this, [&]() {
            const qint64 now = elapsed.elapsed();
            longestGap = qMax(longestGap, now - lastTick);
            lastTick = now;
        });
        heartbeat.start(10);
        auto backend = createEmbeddedBrowserBackend(testNavigationPolicy());
        QVERIFY(backend->ensureWindow());
        const auto creationMs = elapsed.elapsed();
        backend->navigate(QUrl(QString("http://127.0.0.1:%1/ready").arg(server.serverPort())));
        backend->showMaximizedAndActivate();
        QTRY_VERIFY_WITH_TIMEOUT(!backend->isLoading(), 10000);
        const auto readyMs = elapsed.elapsed();
        QWidget *window = nullptr;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollEmbeddedBrowser") window = candidate;
        QVERIFY(window);
        auto *view = window->findChild<QWebEngineView *>();
        QVERIFY(view);
        QPointer<QWebEnginePage> page = view->page();
        QPointer<QWebEngineProfile> profile = page->profile();
        const auto renderer = page->renderProcessPid();
        QVERIFY(renderer > 0);
        for (int i = 0; i < 30; ++i) {
            backend->closeWindow();
            QVERIFY(!backend->isVisible());
            QVERIFY(backend->ensureWindow());
            backend->showMaximizedAndActivate();
            QTest::qWait(10);
            QCOMPARE(window->findChild<QWebEngineView *>(), view);
            QCOMPARE(view->page(), page.data());
            QCOMPARE(page->profile(), profile.data());
            QCOMPARE(page->renderProcessPid(), renderer);
        }
        QCOMPARE(requests, 1);
        int windows = 0;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollEmbeddedBrowser") ++windows;
        QCOMPARE(windows, 1);
        qInfo() << "WebEngine startup:" << qVersion() << "create_ms=" << creationMs
                << "ready_ms=" << readyMs << "max_event_gap_ms=" << longestGap
                << "reopen_cycles=30 renderer_reused=true";
        backend.reset();
        QVERIFY(page.isNull());
        QVERIFY(profile.isNull());
    }



    void refreshShortcutsReloadWithExpectedCachePolicyAndPreserveTyping() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        QList<QByteArray> requests;
        connect(&server, &QTcpServer::newConnection, &server, [&]() {
            while (server.hasPendingConnections()) {
                auto *socket = server.nextPendingConnection();
                connect(socket, &QTcpSocket::readyRead, socket, [&, socket]() {
                    const QByteArray request = socket->property("request").toByteArray() + socket->readAll();
                    socket->setProperty("request", request);
                    if (!request.contains("\r\n\r\n")) return;
                    if (request.startsWith("GET /page ")) requests.append(request.toLower());
                    const QByteArray body("<!doctype html><input id='entry'><div id='editor' contenteditable='true'></div><p>Ready</p>");
                    socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nCache-Control: no-store\r\nContent-Length: " +
                                  QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                    socket->disconnectFromHost();
                });
            }
        });
        auto backend = createEmbeddedBrowserBackend(testNavigationPolicy());
        QVERIFY(backend->ensureWindow());
        QWidget *window = nullptr;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollEmbeddedBrowser") window = candidate;
        QVERIFY(window);
        auto *view = window->findChild<QWebEngineView *>();
        backend->navigate(QUrl(QString("http://127.0.0.1:%1/page").arg(server.serverPort())));
        backend->showMaximizedAndActivate();
        QTRY_VERIFY_WITH_TIMEOUT(!backend->isLoading(), 10000);
        QCOMPARE(requests.size(), 1);
        view->setFocus();
        const QList<QKeySequence> keys = {QKeySequence("F5"), QKeySequence("Ctrl+R"),
            QKeySequence("Shift+R"), QKeySequence("Ctrl+Shift+R"), QKeySequence("Meta+Shift+R"),
            QKeySequence("Ctrl+F5"), QKeySequence("Shift+F5")};
        for (int i = 0; i < keys.size(); ++i) {
            const int previous = requests.size();
            QTest::keySequence(QApplication::focusWidget(), keys[i]);
            QTRY_COMPARE_WITH_TIMEOUT(requests.size(), previous + 1, 10000);
            QTRY_VERIFY_WITH_TIMEOUT(!backend->isLoading(), 10000);
            QCOMPARE(requests.last().contains("cache-control: no-cache"), i >= 2);
        }
        for (const QString &element : {QString("entry"), QString("editor")}) {
            bool focused = false;
            view->page()->runJavaScript(QString("document.getElementById('%1').focus(); true").arg(element),
                                       [&](const QVariant &) { focused = true; });
            QTRY_VERIFY(focused);
            QTest::qWait(100);
            const int previous = requests.size();
            QTest::keyClick(QApplication::focusWidget(), 'R', Qt::ShiftModifier);
            QString typed;
            view->page()->runJavaScript("document.activeElement.value || document.activeElement.textContent",
                                       [&](const QVariant &value) { typed = value.toString(); });
            QTRY_COMPARE(typed, QString("R"));
            QCOMPARE(requests.size(), previous);
        }
        QVERIFY(!window->findChild<QShortcut *>("browserReload")->autoRepeat());
        QVERIFY(!window->findChild<QShortcut *>("browserHardReload")->autoRepeat());
    }

    void separateWindowsShareSessionButNotNavigationOrLifetime() {
        auto backends = createEmbeddedBrowserBackends(testNavigationPolicy());
        QVERIFY(backends.weapons->ensureWindow());
        QVERIFY(backends.inventory->ensureWindow());
        QPointer<QWidget> weapons;
        QPointer<QWidget> inventory;
        for (auto *candidate : QApplication::topLevelWidgets()) {
            if (candidate->objectName() == "godrollWeaponsBrowser") weapons = candidate;
            if (candidate->objectName() == "godrollInventoryBrowser") inventory = candidate;
        }
        QVERIFY(weapons);
        QVERIFY(inventory);
        QVERIFY(weapons != inventory);
        auto *weaponView = weapons->findChild<QWebEngineView *>();
        auto *inventoryView = inventory->findChild<QWebEngineView *>();
        QVERIFY(weaponView);
        QVERIFY(inventoryView);
        QVERIFY(weaponView != inventoryView);
        QPointer<QWebEngineProfile> profile = weaponView->page()->profile();
        QCOMPARE(inventoryView->page()->profile(), profile.data());
        backends.weapons->navigate(QUrl("about:blank"));
        QTRY_VERIFY_WITH_TIMEOUT(!backends.weapons->isLoading(), 10000);
        QCOMPARE(backends.weapons->currentUrl(), QUrl("about:blank"));
        QVERIFY(backends.inventory->requestedUrl().isEmpty());
        backends.weapons->showMaximizedAndActivate();
        QTRY_VERIFY(backends.weapons->isForeground());
        backends.inventory->showMaximizedAndActivate();
        QTRY_VERIFY(backends.inventory->isForeground());
        QVERIFY(!backends.weapons->isForeground());
        backends.weapons->showMaximizedAndActivate();
        QTRY_VERIFY(backends.weapons->isForeground());
        QVERIFY(!backends.inventory->isForeground());
        backends.inventory->closeWindow();
        QVERIFY(backends.weapons->isVisible());
        QVERIFY(!backends.inventory->isVisible());
        QVERIFY(backends.inventory->ensureWindow());
        backends.inventory->showMaximizedAndActivate();
        QCOMPARE(inventory->findChild<QWebEngineView *>(), inventoryView);
        backends.weapons.reset();
        QVERIFY(weapons.isNull());
        QVERIFY(profile);
        QVERIFY(backends.inventory->isVisible());
        backends.inventory->navigate(QUrl("about:blank"));
        QTRY_VERIFY_WITH_TIMEOUT(!backends.inventory->isLoading(), 10000);
        QCOMPARE(backends.inventory->currentUrl(), QUrl("about:blank"));
        backends.inventory.reset();
        QVERIFY(inventory.isNull());
        QVERIFY(profile.isNull());
    }

    void replacingNavigationDoesNotShowAnErrorAndShowsExternalOrigin() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        bool slowRequested = false;
        connect(&server, &QTcpServer::newConnection, &server, [&]() {
            while (server.hasPendingConnections()) {
                auto *socket = server.nextPendingConnection();
                connect(socket, &QTcpSocket::readyRead, socket, [&, socket]() {
                    const auto request = socket->readAll();
                    if (request.contains("/slow")) {
                        slowRequested = true;
                        return; // Keep the first navigation pending.
                    }
                    const QByteArray body("<!doctype html><title>Local browser test</title><p>Ready</p>");
                    socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: " +
                                  QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                    socket->disconnectFromHost();
                });
            }
        });
        auto backend = createEmbeddedBrowserBackend(testNavigationPolicy());
        QVERIFY(backend->ensureWindow());
        const QString base = QString("http://127.0.0.1:%1").arg(server.serverPort());
        backend->navigate(QUrl(base + "/slow"));
        QTRY_VERIFY_WITH_TIMEOUT(slowRequested, 10000);
        QVERIFY(backend->isLoading());
        const QUrl target(base + "/ready");
        backend->navigate(target);
        QCOMPARE(backend->requestedUrl(), target);
        QTRY_VERIFY_WITH_TIMEOUT(!backend->isLoading(), 10000);
        QCOMPARE(backend->currentUrl(), target);
        QWidget *window = nullptr;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollEmbeddedBrowser") window = candidate;
        QVERIFY(window);
        auto *view = window->findChild<QWebEngineView *>();
        QCOMPARE(window->findChild<QStackedWidget *>()->currentWidget(), view);
        auto *origin = window->findChild<QLabel *>("browserOrigin");
        QVERIFY(origin);
        QVERIFY(!origin->isHidden());
        QCOMPARE(origin->text(), "Browsing: " + base);
        QTRY_COMPARE(window->windowTitle(), QString("Local browser test"));
        view->page()->runJavaScript("document.title = 'My Inventory | Godroll.tv'");
        QTRY_COMPARE(window->windowTitle(), QString("My Inventory | Godroll.tv"));
    }


    void visibilityMotionReversesAndPreservesNormalBounds() {
        auto backend = createEmbeddedBrowserBackend(testNavigationPolicy());
        QVERIFY(backend->ensureWindow());
        QWidget *window = nullptr;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollEmbeddedBrowser") window = candidate;
        QVERIFY(window);
        auto *motion = window->findChild<QVariantAnimation *>("browserVisibilityAnimation");
        QVERIFY(motion);
        backend->showMaximizedAndActivate();
        QVERIFY(backend->isVisible());
        QTRY_VERIFY(window->isMaximized());
        window->showNormal();
        window->setGeometry(80, 80, 900, 600);
        QTest::qWait(50);
        const QRect bounds = window->geometry();
        backend->showMaximizedAndActivate();
        QCOMPARE(window->geometry(), bounds); // Raising must not maximize again.
        backend->closeWindow();
        QVERIFY(!backend->isVisible());
        if (motion->state() == QAbstractAnimation::Running) {
            motion->setCurrentTime(motion->duration() / 2);
            auto *overlay = window->findChild<QWidget *>("browserVisibilityOverlay");
            QVERIFY(overlay && overlay->isVisible());
            QVERIFY(!overlay->isWindow()); // No second native alpha can accumulate.
            QVERIFY(window->windowOpacity() > 0 && window->windowOpacity() < 1);
            QCOMPARE(window->geometry(), bounds);
            QVERIFY(window->isVisible()); // Fade finishes before the native hide.
        }
        backend->showMaximizedAndActivate();
        QVERIFY(backend->isVisible());
        QTRY_COMPARE(motion->state(), QAbstractAnimation::Stopped);
        QCOMPARE(window->geometry(), bounds);
        QVERIFY(!window->isMaximized());
        QCOMPARE(window->windowOpacity(), 1.0);
        for (auto *overlay : window->findChildren<QWidget *>("browserVisibilityOverlay"))
            QVERIFY(!overlay->isVisible()); // No stale snapshot can obscure the live page.
        for (int i = 0; i < 10; ++i) {
            backend->closeWindow();
            backend->showMaximizedAndActivate();
        }
        backend->closeWindow();
        QTRY_VERIFY(!window->isVisible());
        QTest::qWait(180);
        QVERIFY(!window->isVisible());
        backend->showMaximizedAndActivate();
        QTRY_COMPARE(motion->state(), QAbstractAnimation::Stopped);
        QCOMPARE(window->geometry(), bounds);
        QVERIFY(backend->isVisible());
    }

    void restoredWindowHasEightResizeTargetsAndNativeFrame() {
        auto backend = createEmbeddedBrowserBackend(testNavigationPolicy());
        QVERIFY(backend->ensureWindow());
        QWidget *window = nullptr;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollEmbeddedBrowser") window = candidate;
        QVERIFY(window);
        backend->showMaximizedAndActivate();
        QTRY_VERIFY(window->isMaximized());
        auto handles = window->findChildren<QWidget *>(QRegularExpression("^browserResize[0-9]+$"));
        QCOMPARE(handles.size(), 8);
        for (auto *handle : handles) QVERIFY(!handle->isVisible());
        window->showNormal();
        window->setGeometry(80, 80, 900, 600);
        QTest::qWait(50);
        for (auto *handle : handles) {
            QVERIFY(handle->isVisible());
            QVERIFY(window->rect().contains(handle->geometry()));
            // Top corner masks leave title-bar button centers unobstructed.
            const QPoint local = handle->mask().isEmpty() ? handle->rect().center() : QPoint(2, 2);
            const auto *hit = window->childAt(handle->mapTo(window, local));
            QCOMPARE(hit, handle);
        }
#ifdef Q_OS_WIN
        if (QGuiApplication::platformName() == "windows") {
            const auto hwnd = reinterpret_cast<HWND>(window->winId());
            QVERIFY(GetWindowLongPtr(hwnd, GWL_STYLE) & WS_THICKFRAME);
            RECT rect;
            QVERIFY(GetWindowRect(hwnd, &rect));
            const int midX = (rect.left + rect.right) / 2, midY = (rect.top + rect.bottom) / 2;
            struct Hit { int x, y; LRESULT expected; };
            const Hit hits[] = {{rect.left + 1, rect.top + 1, HTTOPLEFT},
                {rect.right - 2, rect.top + 1, HTTOPRIGHT},
                {rect.left + 1, rect.bottom - 2, HTBOTTOMLEFT},
                {rect.right - 2, rect.bottom - 2, HTBOTTOMRIGHT},
                {rect.left + 1, midY, HTLEFT}, {rect.right - 2, midY, HTRIGHT},
                {midX, rect.top + 1, HTTOP}, {midX, rect.bottom - 2, HTBOTTOM}};
            for (const auto &hit : hits)
                QCOMPARE(SendMessage(hwnd, WM_NCHITTEST, 0, MAKELPARAM(hit.x, hit.y)), hit.expected);
        }
#endif
    }
};

int main(int argc, char **argv)
{
    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
    QApplication app(argc, argv);
    const QString font = QFileInfo(QString::fromUtf8(__FILE__)).absoluteDir()
        .filePath("../resources/fonts/SpaceGrotesk.ttf");
    if (QFontDatabase::addApplicationFont(font) < 0)
        return 1;
    app.setFont(QFont("Space Grotesk"));
    app.setOrganizationName("GodrollTests");
    app.setApplicationName("EmbeddedBrowserTests");
    QStandardPaths::setTestModeEnabled(true);
    app.setQuitOnLastWindowClosed(false);
    EmbeddedBrowserTests test;
    return QTest::qExec(&test, argc, argv);
}

#include "embedded_browser_tests.moc"
