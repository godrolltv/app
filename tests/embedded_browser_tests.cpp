#include <QtTest>
#include <QCloseEvent>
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
#include <QShortcut>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QElapsedTimer>
#include <QTimer>
#include <QAbstractButton>
#include <QVBoxLayout>
#include <QVariantAnimation>
#ifdef Q_OS_WIN
#include <Windows.h>
#endif
#include "embeddedbrowserwindow.h"
#include "browsertitlebar.h"
#include "browserresize.h"
#include "browsermaximizeoverlay.h"
#include "browserwindowpreferences.h"
#include "browsercontextmenu.h"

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
    void browserContextMenuKeepsActionsAndOpensCurrentPage() {
        QMenu menu;
        QWebEnginePage page;
        menu.addAction(page.action(QWebEnginePage::SavePage));
        menu.addAction(page.action(QWebEnginePage::ViewSource));
        menu.addAction(page.action(QWebEnginePage::DownloadLinkToDisk));
        auto *copy = menu.addAction("Copy");
        QUrl current("https://godroll.tv/123?source=app");
        QList<QUrl> opened;
        configureBrowserContextMenu(&menu, [&]() { return current; }, [&](const QUrl &url) {
            opened.append(url);
            return true;
        }, &page);
        QVERIFY(!menu.actions().contains(page.action(QWebEnginePage::SavePage)));
        QVERIFY(!menu.actions().contains(page.action(QWebEnginePage::ViewSource)));
        QVERIFY(!menu.actions().contains(page.action(QWebEnginePage::DownloadLinkToDisk)));
        QVERIFY(menu.actions().contains(copy));
        QVERIFY(menu.styleSheet().contains("#09d7d0"));
        auto *external = menu.findChild<QAction *>("openPageInDefaultBrowser");
        QVERIFY(external && external->isEnabled());
        QVERIFY(!external->icon().isNull());
        current = QUrl("https://godroll.tv/my-inventory?source=app#weapons");
        external->trigger();
        QCOMPARE(opened, QList<QUrl>{current});
        current = QUrl("javascript:alert(1)");
        external->trigger();
        QCOMPARE(opened.size(), 1);
        QMenu blank;
        configureBrowserContextMenu(&blank, []() { return QUrl("about:blank"); },
                                     [](const QUrl &) { return false; });
        QVERIFY(!blank.findChild<QAction *>("openPageInDefaultBrowser")->isEnabled());
        menu.ensurePolished();
        menu.resize(menu.sizeHint());
        QPixmap preview(menu.size());
        preview.fill(Qt::transparent);
        menu.render(&preview);
        QVERIFY(preview.save(QCoreApplication::applicationDirPath() + "/browser-context-menu.png"));
        menu.setActiveAction(external);
        preview.fill(Qt::transparent);
        menu.render(&preview);
        QVERIFY(preview.save(QCoreApplication::applicationDirPath() + "/browser-context-menu-hover.png"));
        QVERIFY(!menu.isVisible());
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

    void maximizedBoundsFillTheAvailableWorkArea() {
        for (const QRect &work : {QRect(0, 0, 1920, 1040), QRect(-2560, 40, 2560, 1400), QRect(1920, -1080, 1920, 1080)}) {
            const auto bounds = BrowserResize::maximizedBounds(work);
            QCOMPARE(bounds, work);
        }
    }

    void fallbackRestoreUsesTwoThirdsOfTheAvailableScreen() {
        for (const QRect &screen : {QRect(0, 0, 1920, 1040), QRect(-2560, 40, 2560, 1400), QRect(0, 30, 3840, 2130)}) {
            const auto bounds = BrowserResize::defaultRestoredBounds(screen);
            QCOMPARE(bounds.width(), qRound(screen.width() * 2.0 / 3));
            QCOMPARE(bounds.height(), qRound(screen.height() * 2.0 / 3));
            QVERIFY(screen.contains(bounds));
            QVERIFY((bounds.center() - screen.center()).manhattanLength() <= 2);
        }
        QCOMPARE(BrowserResize::defaultRestoredBounds(QRect(0, 0, 400, 300)), QRect(0, 0, 400, 300));
    }

    void titleBarDoubleClickDoesNotStartDragging() {
        QWidget owner;
        BrowserTitleBar bar(&owner);
        int moves = 0, toggles = 0;
        bar.setBeforeMoveHandler([&]() { ++moves; });
        bar.setMaximizeHandler([&]() { ++toggles; });
        auto sendMouse = [&](QEvent::Type type, QPointF point, Qt::MouseButton button, Qt::MouseButtons buttons) {
            QMouseEvent event(type, point, point, button, buttons, Qt::NoModifier);
            QApplication::sendEvent(&bar, &event);
        };
        sendMouse(QEvent::MouseButtonPress, {200, 16}, Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseMove, {201, 16}, Qt::NoButton, Qt::LeftButton);
        QCOMPARE(moves, 0);
        sendMouse(QEvent::MouseButtonRelease, {201, 16}, Qt::LeftButton, Qt::NoButton);
        sendMouse(QEvent::MouseButtonDblClick, {201, 16}, Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseButtonRelease, {201, 16}, Qt::LeftButton, Qt::NoButton);
        QCOMPARE(moves, 0);
        QCOMPARE(toggles, 1);
        sendMouse(QEvent::MouseButtonPress, {200, 16}, Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseMove, {200.0 + QApplication::startDragDistance() + 1, 16}, Qt::NoButton, Qt::LeftButton);
        QCOMPARE(moves, 1);
        sendMouse(QEvent::MouseMove, {300, 16}, Qt::NoButton, Qt::LeftButton);
        QCOMPARE(moves, 1);
        QVERIFY(!owner.isVisible());
    }

    void init() {
        const QSet<QByteArray> customWindowTests = {
            "hiddenWindowResizeTargetsHaveMatchingCursorsAndMasks",
            "hiddenWindowHasEightPixelCornersOnlyWhenRestored",
            "hiddenExplicitMaximizeKeepsRestoreBoundsAndSeparateAnimation",
            "hiddenMaximizeTimelineSettlesAfterReversalMoveAndMinimize",
            "firstDoubleClickRestoreUsesFallbackAndInterruptedSnapshotReleasesInput",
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
            "customTitleBarLayoutAndControls", "coldStartAndRepeatedOpenCloseReuseRenderer",
            "navigationKeepsBrowserVisibleWithoutLoadingScreen",
            "refreshShortcutsReloadWithExpectedCachePolicyAndPreserveTyping",
            "separateWindowsShareSessionButNotNavigationOrLifetime",
            "ownedWindowReusesViewAndRestoresMaximized",
            "visibilityMotionReversesAndPreservesNormalBounds",
            "restoredWindowHasEightResizeTargetsAndNativeFrame"
        };
        if (qEnvironmentVariableIntValue("GODROLL_TEST_WINDOW_LIFECYCLE") != 1 &&
            lifecycleTests.contains(QTest::currentTestFunction()))
            QSKIP("Window open/close tests are opt-in (GODROLL_TEST_WINDOW_LIFECYCLE=1).");
    }

    void nativeWindowBypassesCustomChrome_data() {
        QTest::addColumn<bool>("internalGate");
        QTest::newRow("saved-preference") << true;
    }

    void nativeWindowBypassesCustomChrome() {
        QFETCH(bool, internalGate);
        qputenv("GODROLL_BROWSER_CUSTOM_WINDOW", internalGate ? "1" : "0");
        LauncherSettings().setValue("customBrowserWindow", !internalGate);
        auto backend = createEmbeddedBrowserBackend(testNavigationPolicy());
        QVERIFY(backend->ensureWindow());
        QWidget *window = nullptr;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollEmbeddedBrowser") window = candidate;
        QVERIFY(window);
        QVERIFY(!window->windowFlags().testFlag(Qt::FramelessWindowHint));
        QVERIFY(window->mask().isEmpty());
        auto *bar = window->findChild<QWidget *>("browserTitleBar");
        QVERIFY(bar && bar->isHidden());
        for (auto *child : window->findChildren<QWidget *>())
            QVERIFY(!child->objectName().startsWith("browserResize"));
        window->setWindowState(Qt::WindowMaximized);
        QVERIFY(window->isMaximized());
        QVERIFY(window->mask().isEmpty());
        QVERIFY(!window->findChild<QWidget *>("browserMaximizeOverlay"));
        QVERIFY(!window->isVisible());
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

    void launcherPreviewDoesNotCreateOrShowAnEmptyWindow() {
        auto backend = createEmbeddedBrowserBackend(testNavigationPolicy());
        const auto before = QApplication::topLevelWidgets().size();
        QVERIFY(!backend->showExistingToolWindowWithoutActivation());
        QCOMPARE(QApplication::topLevelWidgets().size(), before);
        QVERIFY(backend->ensureWindow());
        QVERIFY(!backend->showExistingToolWindowWithoutActivation());
        QVERIFY(!backend->isVisible());
        LauncherSettings().setValue("customBrowserWindow", false);
        LauncherSettings().setValue("hideBrowserHeader", false);
        QVERIFY(backend->recreateWindow());
        QVERIFY(!backend->showExistingToolWindowWithoutActivation());
        QVERIFY(!backend->isVisible());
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

    void appearanceRefreshKeepsViewAndRoundsMaximizedWindow() {
        auto backend = createEmbeddedBrowserBackend(testNavigationPolicy());
        QVERIFY(backend->ensureWindow());
        QWidget *window = nullptr;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollEmbeddedBrowser") window = candidate;
        QVERIFY(window);
        auto *view = window->findChild<QWebEngineView *>();
        QVERIFY(view);
        window->setWindowState(Qt::WindowMaximized);
        LauncherSettings().setValue("browserWindowMargin", 32);
        LauncherSettings().setValue("browserWindowOpacity", 75);
        backend->refreshAppearance();
        QCOMPARE(window->findChild<QWebEngineView *>(), view);
        QVERIFY(!window->isVisible());
        QVERIFY(!window->isMaximized());
        QVERIFY(window->property("browserMarginMaximized").toBool());
        QCOMPARE(window->geometry(), window->screen()->geometry().adjusted(32, 32, -32, -32));
        QVERIFY(!window->mask().isEmpty());
        QVERIFY(!window->mask().contains(QPoint(0, 0)));
        QVERIFY(window->mask().contains(QPoint(8, 8)));
        QVERIFY(qAbs(window->windowOpacity() - 0.75) < 0.01);
        LauncherSettings().setValue("browserWindowMargin", 0);
        backend->refreshAppearance();
        QVERIFY(!window->isMaximized());
        QVERIFY(window->property("browserMarginMaximized").toBool());
        QCOMPARE(window->geometry(), window->screen()->geometry());
        QVERIFY(!window->mask().isEmpty());
    }

    void liveResizeInterpolatesActualWindowGeometry() {
        LauncherSettings().setValue("browserWindowMargin", 32);
        auto backend = createEmbeddedBrowserBackend(testNavigationPolicy());
        QVERIFY(backend->ensureWindow());
        QWidget *window = nullptr;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollEmbeddedBrowser") window = candidate;
        QVERIFY(window);
        window->setGeometry(50, 50, 640, 480);
        const QRect original = window->geometry();
        window->setProperty("testAnimateHiddenMaximize", true);
        auto *button = window->findChild<QAbstractButton *>("browserMaximize");
        auto *motion = window->findChild<QVariantAnimation *>("browserMaximizeAnimation");
        QVERIFY(button && motion);
        button->click();
        motion->setCurrentTime(motion->duration() / 2);
        const QRect midway = window->geometry();
        QVERIFY(midway != original);
        QVERIFY(midway != motion->endValue().toRect());
        QVERIFY(!window->findChild<QWidget *>("browserMaximizeOverlay"));
        motion->setCurrentTime(motion->duration());
        QVERIFY(window->property("browserMarginMaximized").toBool());
        button->click();
        motion->setCurrentTime(motion->duration());
        QCOMPARE(window->geometry(), original);
        QVERIFY(!window->isVisible());
    }

    void maximizeSnapshotFadesWithoutStretching() {
        QPixmap snapshot(100, 50);
        snapshot.fill(Qt::red);
        {
            QPainter painter(&snapshot);
            painter.fillRect(QRect(10, 10, 10, 10), Qt::green);
        }
        QWidget owner;
        BrowserMaximizeOverlay overlay(&owner, snapshot, QRect(0, 0, 200, 100));
        overlay.setFrame(QRect(0, 0, 200, 100));
        const QImage before = overlay.grab().toImage();
        QCOMPARE(before.pixelColor(15, 15), QColor(Qt::green));
        QCOMPARE(before.pixelColor(30, 30), QColor(Qt::red));
        QVERIFY(before.pixelColor(150, 50).alpha() <= 1);
        overlay.setFadeProgress(1.0);
        const QImage after = overlay.grab().toImage();
        QVERIFY(after.pixelColor(15, 15).alpha() <= 1);
        QVERIFY(!owner.isVisible());
        QVERIFY(!overlay.isVisible());
    }

    void hiddenTitleBarUsesBoldPlainTextAndElidesLongTitles() {
        QWidget window;
        auto *bar = new BrowserTitleBar(&window);
        bar->resize(560, 32);
        bar->setPageTitle("My Inventory | Godroll.tv");
        auto *label = bar->findChild<QLabel *>("browserBrandText");
        QVERIFY(label);
        QCOMPARE(label->font().weight(), QFont::Bold);
        QCOMPARE(label->textFormat(), Qt::PlainText);
        QCOMPARE(label->text(), QString("My Inventory | Godroll.tv"));
        bar->setPageTitle(QString(300, 'W'));
        QVERIFY(label->text().size() < 300);
        QCOMPARE(label->accessibleName(), QString(300, 'W'));
        bar->setPageTitle("<b>Weapon</b>");
        QCOMPARE(label->text(), QString("<b>Weapon</b>"));
        bar->setPageTitle({});
        QCOMPARE(label->text(), QString("Godroll.tv"));
        QVERIFY(!window.isVisible());
        const QString evidence = QFileInfo(QString::fromUtf8(__FILE__)).absoluteDir().filePath("../.impeccable/review");
        QVERIFY(QDir().mkpath(evidence));
        QVERIFY(bar->grab().save(evidence + "/browser-title-bold.png"));
        bar->setPageTitle("My Inventory | Godroll.tv");
        QVERIFY(bar->grab().save(evidence + "/browser-title-page.png"));
        QVERIFY(!window.isVisible());
    }

    void resizeRegionsHaveGenerousCornersAndPreserveWindowButtons() {
        const QSizeF size(900, 600);
        QCOMPARE(BrowserResize::edgesAt({8, 24}, size), Qt::LeftEdge | Qt::TopEdge);
        QCOMPARE(BrowserResize::edgesAt({24, 8}, size), Qt::LeftEdge | Qt::TopEdge);
        QCOMPARE(BrowserResize::edgesAt({876, 8}, size), Qt::RightEdge | Qt::TopEdge);
        QCOMPARE(BrowserResize::edgesAt({892, 24}, size), Qt::RightEdge | Qt::TopEdge);
        QCOMPARE(BrowserResize::edgesAt({24, 576}, size), Qt::LeftEdge | Qt::BottomEdge);
        QCOMPARE(BrowserResize::edgesAt({876, 576}, size), Qt::RightEdge | Qt::BottomEdge);
        QCOMPARE(BrowserResize::edgesAt({9, 300}, size), Qt::Edges(Qt::LeftEdge));
        QCOMPARE(BrowserResize::edgesAt({890, 300}, size), Qt::Edges(Qt::RightEdge));
        QVERIFY(!BrowserResize::edgesAt({874, 16}, size)); // Windows close center.
        QVERIFY(!BrowserResize::edgesAt({18, 16}, size)); // macOS close center.
        QVERIFY(!BrowserResize::edgesAt({-1, 300}, size));
        QVERIFY(!BrowserResize::edgesAt({450, 300}, size));
        for (qreal dpr : {1.0, 1.25, 1.5, 2.0})
            QCOMPARE(BrowserResize::edgesAt(QPointF(24, 8) * dpr / dpr, size * dpr / dpr),
                     Qt::LeftEdge | Qt::TopEdge);
    }

    void hiddenWindowResizeTargetsHaveMatchingCursorsAndMasks() {
        auto backend = createEmbeddedBrowserBackend(testNavigationPolicy());
        QVERIFY(backend->ensureWindow());
        QWidget *window = nullptr;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollEmbeddedBrowser") window = candidate;
        QVERIFY(window);
        window->resize(900, 600);
        QResizeEvent resize(window->size(), window->size());
        QApplication::sendEvent(window, &resize);
        auto *topLeft = window->findChild<QWidget *>(QString("browserResize%1").arg(int(Qt::LeftEdge | Qt::TopEdge)));
        QVERIFY(topLeft);
        QCOMPARE(topLeft->size(), QSize(28, 28));
        QCOMPARE(topLeft->cursor().shape(), Qt::SizeFDiagCursor);
        QVERIFY(topLeft->mask().contains(QPoint(24, 8)));
        QVERIFY(topLeft->mask().contains(QPoint(8, 24)));
        QVERIFY(!topLeft->mask().contains(QPoint(18, 16)));
        QVERIFY(!window->findChild<QWidget *>("browserResizeGrip"));
        auto *bottomRight = window->findChild<QWidget *>(QString("browserResize%1").arg(int(Qt::RightEdge | Qt::BottomEdge)));
        QVERIFY(bottomRight);
        QCOMPARE(bottomRight->size(), QSize(28, 28));
        QCOMPARE(bottomRight->cursor().shape(), Qt::SizeFDiagCursor);
        QVERIFY(!window->isVisible());
    }

    void hiddenWindowHasEightPixelCornersOnlyWhenRestored() {
        auto backend = createEmbeddedBrowserBackend(testNavigationPolicy());
        QVERIFY(backend->ensureWindow());
        QWidget *window = nullptr;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollEmbeddedBrowser") window = candidate;
        QVERIFY(window);
        window->resize(900, 600);
        QResizeEvent resized(window->size(), window->size());
        QApplication::sendEvent(window, &resized);
        const QRegion rounded = window->mask();
        QVERIFY(!rounded.isEmpty());
        QVERIFY(!rounded.contains(QPoint(0, 0)));
        QVERIFY(!rounded.contains(QPoint(899, 0)));
        QVERIFY(!rounded.contains(QPoint(0, 599)));
        QVERIFY(!rounded.contains(QPoint(899, 599)));
        QVERIFY(rounded.contains(QPoint(8, 0)));
        QVERIFY(rounded.contains(QPoint(0, 8)));
        QVERIFY(rounded.contains(QPoint(899, 8)));
        QVERIFY(rounded.contains(QPoint(8, 599)));
        QVERIFY(rounded.contains(QPoint(4, 4))); // Resize remains reachable.
        QVERIFY(rounded.contains(window->rect().center()));
        window->setWindowState(Qt::WindowMaximized);
        QVERIFY(window->mask().isEmpty());
        window->setWindowState(Qt::WindowNoState);
        QCOMPARE(window->mask(), rounded);
        window->setWindowState(Qt::WindowFullScreen);
        QVERIFY(window->mask().isEmpty());
        window->setWindowState(Qt::WindowNoState);
        QCOMPARE(window->mask(), rounded);
        QVERIFY(!window->isVisible());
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

    void hiddenExplicitMaximizeKeepsRestoreBoundsAndSeparateAnimation() {
        auto backend = createEmbeddedBrowserBackend(testNavigationPolicy());
        QVERIFY(backend->ensureWindow());
        QWidget *window = nullptr;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollEmbeddedBrowser") window = candidate;
        QVERIFY(window);
        window->setGeometry(80, 80, 640, 480);
        const QRect original = window->geometry();
        auto *maximize = window->findChild<QAbstractButton *>("browserMaximize");
        auto *motion = window->findChild<QVariantAnimation *>("browserMaximizeAnimation");
        auto *visibility = window->findChild<QVariantAnimation *>("browserVisibilityAnimation");
        QVERIFY(maximize && motion && visibility);
        QVERIFY(motion != visibility);
        QCOMPARE(motion->duration(), 220);
        QCOMPARE(motion->easingCurve().type(), QEasingCurve::OutCubic);
        maximize->click();
        QVERIFY(window->property("browserMarginMaximized").toBool());
        QVERIFY(!window->mask().isEmpty());
        QVERIFY(!window->isVisible());
        maximize->click();
        QVERIFY(!window->isMaximized());
        QCOMPARE(window->geometry(), original);
        QVERIFY(!window->mask().isEmpty());
        QCOMPARE(visibility->state(), QAbstractAnimation::Stopped);
        QVERIFY(!window->isVisible());
    }

    void hiddenMaximizeTimelineSettlesAfterReversalMoveAndMinimize() {
        auto backend = createEmbeddedBrowserBackend(testNavigationPolicy());
        QVERIFY(backend->ensureWindow());
        QWidget *window = nullptr;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollEmbeddedBrowser") window = candidate;
        QVERIFY(window);
        window->setGeometry(80, 80, 640, 480);
        window->setProperty("testAnimateHiddenMaximize", true);
        const QRect original = window->geometry();
        auto *maximize = window->findChild<QAbstractButton *>("browserMaximize");
        auto *bar = window->findChild<QWidget *>("browserTitleBar");
        auto *motion = window->findChild<QVariantAnimation *>("browserMaximizeAnimation");
        QVERIFY(maximize && motion && bar);
        auto *view = window->findChild<QWebEngineView *>();
        QVERIFY(view);
        // Resolve the initial hidden layout before comparing viewport sizes.
        window->grab();

        for (int cycle = 0; cycle < 20; ++cycle) {
            maximize->click();
            QCOMPARE(motion->state(), QAbstractAnimation::Running);
            QCOMPARE(maximize->accessibleName(), QString("Restore"));
            motion->setCurrentTime(60);
            QVERIFY(!window->findChild<QWidget *>("browserMaximizeOverlay"));
            for (int frame : {65, 90, 120}) {
                motion->setCurrentTime(frame);
                QVERIFY(window->width() >= window->minimumWidth());
                QVERIFY(window->height() >= window->minimumHeight());
                QVERIFY(!window->isMaximized());
            }
            maximize->click();
            QCOMPARE(maximize->accessibleName(), QString("Maximize"));
            motion->setCurrentTime(70);
            maximize->click();
            QCOMPARE(maximize->accessibleName(), QString("Restore"));
            motion->setCurrentTime(motion->duration());
            QVERIFY(window->property("browserMarginMaximized").toBool());
            QVERIFY(!window->findChild<QWidget *>("browserMaximizeOverlay"));
            QCOMPARE(window->windowOpacity(), 1.0);
            QVERIFY(!window->property("browserMaximizeTarget").isValid());
            const QRect maximizedBounds = window->geometry();
            maximize->click();
            motion->setCurrentTime(80);
            QVERIFY(window->geometry() != maximizedBounds);
            QVERIFY(!window->isMaximized());
            for (const auto oldState : {Qt::WindowStates(Qt::WindowMaximized),
                                       Qt::WindowMaximized | Qt::WindowActive}) {
                QWindowStateChangeEvent repeatedState(oldState);
                QApplication::sendEvent(window, &repeatedState);
                QCOMPARE(motion->state(), QAbstractAnimation::Running);
                QCOMPARE(window->property("browserMaximizeTarget").toBool(), false);
            }
            // A click alone must not start a move or interrupt a double-click.
            QMouseEvent press(QEvent::MouseButtonPress, QPointF(200, 16), QPointF(320, 106),
                              Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(bar, &press);
            QCOMPARE(motion->state(), QAbstractAnimation::Running);
            QMouseEvent drag(QEvent::MouseMove, QPointF(230, 16), QPointF(350, 106),
                             Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(bar, &drag);
            QCOMPARE(motion->state(), QAbstractAnimation::Stopped);
            QVERIFY(!window->isMaximized());
            QCOMPARE(window->geometry(), original);
            QCOMPARE(maximize->accessibleName(), QString("Maximize"));
            QVERIFY(!window->isVisible());
        }

        maximize->click();
        motion->setCurrentTime(60);
        window->setWindowState(Qt::WindowMinimized);
        QVERIFY(window->isMinimized());
        QVERIFY(window->property("browserMarginMaximized").toBool());
        QCOMPARE(motion->state(), QAbstractAnimation::Stopped);
        QVERIFY(!window->property("browserMaximizeTarget").isValid());
        window->setWindowState(Qt::WindowMaximized);
        maximize->click();
        motion->setCurrentTime(motion->duration());
        QCOMPARE(window->geometry(), original);
        QVERIFY(!window->isMaximized());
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

    void snapshotCanvasPreservesImageSizeWithoutTakingFocus() {
        QWidget owner;
        owner.resize(640, 480);
        owner.setStyleSheet("background: #1a1a1a;");
        BrowserTitleBar bar(&owner);
        bar.setGeometry(0, 0, 640, 32);
        bar.setPageTitle("My Inventory | Godroll.tv");
        const QPixmap snapshot = owner.grab();
        BrowserMaximizeOverlay overlay(&owner, snapshot, QRect(-100, 40, 900, 600));
        const QRect canvas = overlay.geometry();
        QVERIFY(overlay.windowFlags().testFlag(Qt::WindowDoesNotAcceptFocus));
        QVERIFY(!overlay.windowFlags().testFlag(Qt::WindowTransparentForInput));
        QVERIFY(!overlay.windowFlags().testFlag(Qt::WindowStaysOnTopHint));
        QVERIFY(overlay.testAttribute(Qt::WA_ShowWithoutActivating));
        const QString evidence = QFileInfo(QString::fromUtf8(__FILE__)).absoluteDir().filePath("../.impeccable/review");
        QVERIFY(QDir().mkpath(evidence));
        int frameIndex = 0;
        for (const QRect &frame : {QRect(0, 100, 640, 480), QRect(-50, 70, 770, 540)}) {
            overlay.setFrame(frame);
            QCOMPARE(overlay.frame(), frame);
            QCOMPARE(overlay.geometry(), canvas);
            QCOMPARE(owner.size(), QSize(640, 480));
            const QImage image = overlay.grab().toImage();
            QCOMPARE(image.pixelColor(0, 0).alpha(), 1);
            QVERIFY(image.pixelColor(frame.center() - canvas.topLeft()).alpha() > 0);
            QVERIFY(image.save(evidence + QString("/browser-maximize-snapshot-%1.png").arg(++frameIndex)));
        }
        QVERIFY(!owner.isVisible());
        QVERIFY(!overlay.isVisible());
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

    void hiddenWindowButtonsAnimateHoverInBothDirections() {
        QWidget window;
        BrowserTitleBar bar(&window);
        for (const auto *name : {"browserMinimize", "browserMaximize", "browserClose"}) {
            auto *button = bar.findChild<QAbstractButton *>(name);
            QVERIFY(button);
            auto *motion = button->findChild<QVariantAnimation *>("browserButtonHoverAnimation");
            QVERIFY(motion);
            QEnterEvent enter(QPointF(10, 10), QPointF(10, 10), QPointF(10, 10));
            QApplication::sendEvent(button, &enter);
            QCOMPARE(motion->endValue().toReal(), 1.0);
            motion->setCurrentTime(70);
            const qreal midpoint = motion->currentValue().toReal();
            QVERIFY(midpoint > 0 && midpoint < 1);
            QEvent leave(QEvent::Leave);
            QApplication::sendEvent(button, &leave);
            QCOMPARE(motion->startValue().toReal(), midpoint);
            QCOMPARE(motion->endValue().toReal(), 0.0);
            motion->setCurrentTime(motion->duration());
            QCOMPARE(motion->currentValue().toReal(), 0.0);
        }
        QVERIFY(!window.isVisible());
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

    void customTitleBarLayoutAndControls_data() {
        QTest::addColumn<bool>("mac");
        QTest::addColumn<int>("width");
        QTest::newRow("windows-narrow") << false << 560;
        QTest::newRow("windows-desktop") << false << 1280;
        QTest::newRow("mac-layout-narrow") << true << 560;
        QTest::newRow("mac-layout-desktop") << true << 1280;
    }

    void customTitleBarLayoutAndControls() {
        QFETCH(bool, mac);
        QFETCH(int, width);
        QWidget window;
        window.setWindowFlag(Qt::FramelessWindowHint);
        window.resize(width, 300);
        auto *layout = new QVBoxLayout(&window);
        layout->setContentsMargins(0, 0, 0, 0);
        auto *bar = new BrowserTitleBar(&window, mac ? BrowserTitleBar::ControlPlacement::MacLeft
                                                   : BrowserTitleBar::ControlPlacement::WindowsRight);
        layout->addWidget(bar); layout->addStretch();
        window.show();
        QTest::qWait(50);
        window.setFocusPolicy(Qt::StrongFocus);
        window.setFocus(Qt::OtherFocusReason);
        QTest::mouseMove(bar, QPoint(width / 2, 26));
        QTest::qWait(120);
        auto *brand = bar->findChild<QWidget *>("browserBrand");
        auto *close = bar->findChild<QAbstractButton *>("browserClose");
        auto *minimize = bar->findChild<QAbstractButton *>("browserMinimize");
        auto *maximize = bar->findChild<QAbstractButton *>("browserMaximize");
        QVERIFY(brand && close && minimize && maximize);
        QCOMPARE(bar->height(), 32);
        QCOMPARE(bar->findChild<QLabel *>("browserBrandText")->text(), QString("Godroll.tv"));
        QVERIFY(qAbs(brand->geometry().center().x() - bar->rect().center().x()) <= 1);
        const int closeX = close->mapTo(bar, QPoint()).x();
        const int minimizeX = minimize->mapTo(bar, QPoint()).x();
        const int maximizeX = maximize->mapTo(bar, QPoint()).x();
        if (mac) { QVERIFY(closeX < minimizeX); QVERIFY(minimizeX < maximizeX); QVERIFY(maximizeX + maximize->width() < brand->x()); }
        else { QVERIFY(minimizeX < maximizeX); QVERIFY(maximizeX < closeX); QVERIFY(minimizeX > brand->geometry().right()); }
        const QString evidence = QFileInfo(QString::fromUtf8(__FILE__)).absoluteDir().filePath("../.impeccable/review");
        QVERIFY(QDir().mkpath(evidence));
        const QString prefix = evidence + QString("/browser-header-%1-%2").arg(mac ? "mac-layout" : "windows").arg(width);
        QVERIFY(bar->grab().save(prefix + ".png"));
        close->setFocus(Qt::TabFocusReason);
        QTRY_VERIFY(close->hasFocus());
        QVERIFY(bar->grab().save(prefix + "-focus.png"));
        const QList<QAbstractButton *> tabOrder = mac ? QList<QAbstractButton *>{close, minimize, maximize}
                                                    : QList<QAbstractButton *>{minimize, maximize, close};
        tabOrder[0]->setFocus(Qt::TabFocusReason);
        QTest::keyClick(tabOrder[0], Qt::Key_Tab);
        QTRY_VERIFY(tabOrder[1]->hasFocus());
        QTest::keyClick(tabOrder[1], Qt::Key_Tab);
        QTRY_VERIFY(tabOrder[2]->hasFocus());
        QTest::keyClick(tabOrder[2], Qt::Key_Tab, Qt::ShiftModifier);
        QTRY_VERIFY(tabOrder[1]->hasFocus());
        QTest::keyClick(tabOrder[1], Qt::Key_Tab, Qt::ShiftModifier);
        QTRY_VERIFY(tabOrder[0]->hasFocus());
        QTest::mouseClick(maximize, Qt::LeftButton);
        QTRY_VERIFY(window.isMaximized());
        QCOMPARE(maximize->accessibleName(), QString("Restore"));
        QTest::mouseClick(maximize, Qt::LeftButton);
        QTRY_VERIFY(!window.isMaximized());
        QCOMPARE(maximize->accessibleName(), QString("Maximize"));
        QTest::mouseDClick(bar, Qt::LeftButton, {}, QPoint(width / 2, 24));
        QTRY_VERIFY(window.isMaximized());
        window.showNormal();
        QTest::mouseClick(minimize, Qt::LeftButton);
        QTRY_VERIFY(window.isMinimized());
        window.showNormal();
        QTest::mouseClick(close, Qt::LeftButton);
        QVERIFY(!window.isVisible());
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

    void navigationKeepsBrowserVisibleWithoutLoadingScreen_data() {
        QTest::addColumn<bool>("closePrevious");
        QTest::newRow("previous-window-hidden") << true;
        QTest::newRow("previous-window-visible") << false;
    }

    void navigationKeepsBrowserVisibleWithoutLoadingScreen() {
        QFETCH(bool, closePrevious);
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        int slowRequests = 0;
        connect(&server, &QTcpServer::newConnection, &server, [&]() {
            while (server.hasPendingConnections()) {
                auto *socket = server.nextPendingConnection();
                connect(socket, &QTcpSocket::readyRead, socket, [&, socket]() {
                    const auto request = socket->readAll();
                    if (request.contains("/slow")) {
                        ++slowRequests;
                        return;
                    }
                    if (request.contains("/redirect")) {
                        socket->write("HTTP/1.1 302 Found\r\nLocation: /latest\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    } else {
                        const QByteArray name = request.contains("/latest") ? "Latest weapon" : "Previous weapon";
                        const QByteArray body = "<!doctype html><title>" + name + "</title><h1>" + name + "</h1>";
                        socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: " +
                            QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                    }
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
        auto *stack = window->findChild<QStackedWidget *>();
        QVERIFY(view && stack);
        QVERIFY(!window->findChild<QWidget *>("browserLoading"));
        QCOMPARE(stack->count(), 2); // Browser and recoverable error only.
        auto *error = stack->widget(1);
        QVERIFY(error);
        const QString base = QString("http://127.0.0.1:%1").arg(server.serverPort());
        backend->navigate(QUrl(base + "/previous"));
        backend->showMaximizedAndActivate();
        QTRY_VERIFY_WITH_TIMEOUT(!backend->isLoading(), 10000);
        QTRY_COMPARE(window->windowTitle(), QString("Previous weapon"));
        QCOMPARE(stack->currentWidget(), view);
        if (closePrevious) backend->closeWindow();
        backend->navigate(QUrl(base + "/slow"));
        QCOMPARE(stack->currentWidget(), view); // Before processing any event.
        QVERIFY(!view->isHidden());
        QCOMPARE(window->windowTitle(), QString("Previous weapon"));
        backend->showMaximizedAndActivate();
        QTRY_COMPARE_WITH_TIMEOUT(slowRequests, 1, 10000);
        QCOMPARE(stack->currentWidget(), view);
        QVERIFY(!view->isHidden());
        QVERIFY(backend->isVisible());
        const QString evidence = QDir::currentPath() + "/browser-navigation-review";
        QVERIFY(QDir().mkpath(evidence));
        window->showNormal();
        window->resize(960, 640);
        QTest::qWait(100);
        QCOMPARE(window->size(), QSize(960, 640));
        QVERIFY(window->grab().save(evidence + (closePrevious ? "/reopened.png" : "/visible.png")));
        backend->navigate(QUrl(base + "/slow-again"));
        QTRY_COMPARE_WITH_TIMEOUT(slowRequests, 2, 10000);
        QCOMPARE(stack->currentWidget(), view);
        backend->navigate(QUrl(base + "/redirect"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend->isLoading(), 10000);
        QCOMPARE(backend->currentUrl(), QUrl(base + "/latest"));
        QCOMPARE(stack->currentWidget(), view);
        QTRY_COMPARE(window->windowTitle(), QString("Latest weapon"));
        QCOMPARE(window->findChild<QWebEngineView *>(), view);

        backend->navigate(QUrl(base + "/slow-closed"));
        backend->closeWindow();
        backend->navigate(QUrl(base + "/latest"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend->isLoading(), 10000);
        QVERIFY(!backend->isVisible()); // Completion must not reopen a closed window.

        QTcpServer unavailable;
        QVERIFY(unavailable.listen(QHostAddress::LocalHost, 0));
        const auto port = unavailable.serverPort();
        unavailable.close();
        backend->navigate(QUrl(QString("http://127.0.0.1:%1/unavailable").arg(port)));
        QCOMPARE(stack->currentWidget(), view);
        QTRY_VERIFY_WITH_TIMEOUT(!backend->isLoading(), 10000);
        QCOMPARE(stack->currentWidget(), error);
        QVERIFY(view->isHidden());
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

    void ownedWindowReusesViewAndRestoresMaximized() {
        auto backend = createEmbeddedBrowserBackend(testNavigationPolicy());
        QVERIFY(backend->ensureWindow());
        QWidget *window = nullptr;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollEmbeddedBrowser") window = candidate;
        QVERIFY(window);
        auto *view = window->findChild<QWebEngineView *>();
        QVERIFY(view);
        QVERIFY(!view->page()->profile()->isOffTheRecord());
        QCOMPARE(view->page()->profile()->persistentCookiesPolicy(), QWebEngineProfile::ForcePersistentCookies);
        backend->navigate(QUrl("about:blank"));
        backend->showMaximizedAndActivate();
        QVERIFY(backend->isVisible());
        QTRY_VERIFY(window->isMaximized());
        QVERIFY(!window->isFullScreen());
        QVERIFY(!window->windowFlags().testFlag(Qt::WindowStaysOnTopHint));
        QTRY_VERIFY_WITH_TIMEOUT(!backend->isLoading(), 10000);
        QCOMPARE(backend->currentUrl(), QUrl("about:blank"));
        backend->closeWindow();
        QVERIFY(!backend->isVisible());
        QTRY_VERIFY(!window->isVisible());
        QVERIFY(backend->ensureWindow());
        backend->showMaximizedAndActivate();
        QVERIFY(window->isVisible());
        QVERIFY(!window->windowFlags().testFlag(Qt::WindowStaysOnTopHint));
        QTRY_VERIFY(window->isMaximized());
        QVERIFY(!window->isFullScreen());
        window->showMinimized();
        QVERIFY(!backend->isVisible());
        QVERIFY(!backend->isForeground());
        backend->showMaximizedAndActivate();
        QTRY_VERIFY(window->isMaximized());
        QVERIFY(!window->isMinimized());
        QVERIFY(backend->isVisible());
        QVERIFY(!window->windowFlags().testFlag(Qt::WindowStaysOnTopHint));
        QVERIFY(!window->isFullScreen());
        QCOMPARE(window->findChild<QWebEngineView *>(), view);
        int count = 0;
        for (auto *candidate : QApplication::topLevelWidgets())
            if (candidate->objectName() == "godrollEmbeddedBrowser") ++count;
        QCOMPARE(count, 1);
        window->close();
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
