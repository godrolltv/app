#include "browserprocess.h"
#include "embeddedbrowserwindow.h"
#include "browserwindowpreferences.h"
#include "focustrace.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QFontDatabase>
#include <QIcon>
#include <QProcessEnvironment>
#include <QFileInfo>
#include <cstdio>
#include <cstdlib>
#include <QJsonDocument>
#include <QUuid>
#include <QWindow>
#include <utility>

#ifdef Q_OS_WIN
#include <Windows.h>
#endif

namespace {
constexpr qsizetype MaxMessageBytes = 64 * 1024;
QByteArray packet(const QJsonObject &message) {
    return QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n';
}
bool allowedUrl(const QUrl &url) {
    return url.isValid() && url.scheme() == "https" && url.host() == "godroll.tv" &&
           url.userInfo().isEmpty() && url.port(443) == 443;
}
}

BrowserProcessController::BrowserProcessController(QObject *parent) : QObject(parent) {
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(20000);
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    // A startup-launched GUI process may have no usable stderr handle. Give
    // Chromium a real pipe and retain its diagnostics instead of forwarding it.
    m_process.setProcessChannelMode(QProcess::SeparateChannels);
    m_process.setStandardOutputFile(QProcess::nullDevice());
    connect(&m_process, &QProcess::readyReadStandardError, this, &BrowserProcessController::captureStandardError);
    m_recoveryTimer.setSingleShot(true);
    connect(&m_recoveryTimer, &QTimer::timeout, this, [this]() {
        if (!m_stopping) start();
    });
#ifdef Q_OS_WIN
    connect(&m_process, &QProcess::started, this, [this]() {
        if (m_job) CloseHandle(m_job);
        m_job = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        HANDLE child = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, DWORD(m_process.processId()));
        if (!m_job || !child || !SetInformationJobObject(m_job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) ||
            !AssignProcessToJobObject(m_job, child)) {
            qWarning() << "Godroll.tv browser process cleanup could not use a Windows job.";
            if (m_job) { CloseHandle(m_job); m_job = nullptr; }
        }
        if (child) CloseHandle(child);
    });
#endif
    connect(&m_server, &QLocalServer::newConnection, this, [this]() {
        while (m_server.hasPendingConnections()) {
            auto *socket = m_server.nextPendingConnection();
            if (m_socket) { socket->abort(); socket->deleteLater(); continue; }
            m_socket = socket;
            socket->setReadBufferSize(MaxMessageBytes + 1);
            connect(socket, &QLocalSocket::readyRead, this, &BrowserProcessController::receive);
            connect(socket, &QLocalSocket::disconnected, this, [this, socket]() {
                if (m_socket == socket) {
                    m_socket = nullptr;
                    m_authenticated = false;
                    m_ready = false;
                    setVisibility(false, false);
                }
                socket->deleteLater();
            });
        }
    });
    connect(&m_timeout, &QTimer::timeout, this, [this]() {
        m_timedOut = true;
        writeFocusTrace("browser.start-timeout", {{"attempt", m_recoveryAttempt}});
        m_process.kill();
    });
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        writeFocusTrace("browser.process-error", {{"error", int(error)}, {"message", m_process.errorString()}});
        // FailedToStart does not emit finished; use the same bounded cleanup.
        if (error == QProcess::FailedToStart) recover(-1, QProcess::CrashExit);
    });
    connect(&m_process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        captureStandardError();
#ifdef Q_OS_WIN
        if (m_job) { CloseHandle(m_job); m_job = nullptr; }
#endif
        recover(code, status);
    });
}

BrowserProcessController::~BrowserProcessController() {
    shutdown();
    // Only application teardown waits briefly for profile/cookie flushing.
    // Startup, commands, and failure recovery never wait on the helper.
    if (m_process.state() != QProcess::NotRunning && !m_process.waitForFinished(1500)) {
        m_process.kill();
        m_process.waitForFinished(500);
    }
#ifdef Q_OS_WIN
    if (m_job) CloseHandle(m_job);
#endif
}

bool BrowserProcessController::start() {
    if (m_recoveryTimer.isActive()) return true;
    if (m_process.state() != QProcess::NotRunning) return !m_failed;
    if (m_socket) { auto *socket = m_socket.data(); m_socket = nullptr; socket->disconnect(this); socket->abort(); socket->deleteLater(); }
    m_server.close();
    m_input.clear();
    m_authenticated = m_ready = m_stopping = m_failed = false;
    m_timedOut = false;
    m_healthySince.invalidate();
    m_token = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString name = "godroll-browser-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!m_server.listen(name)) {
        fail("The in-app browser couldn't connect to the launcher. Please try again.");
        return false;
    }
    m_timeout.start();
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("QT_FORCE_STDERR_LOGGING", "1");
    auto flags = environment.value("QTWEBENGINE_CHROMIUM_FLAGS");
    flags += " --enable-logging=stderr";
    environment.insert("QTWEBENGINE_CHROMIUM_FLAGS", flags.trimmed());
    environment.insert("GODROLL_BROWSER_RECOVERY_ATTEMPT", QString::number(m_recoveryAttempt));
    m_process.setProcessEnvironment(environment);
    m_process.setWorkingDirectory(QCoreApplication::applicationDirPath());
    writeFocusTrace("browser.start", {{"attempt", m_recoveryAttempt}});
    m_process.start(QCoreApplication::applicationFilePath(), {"--browser-host", name, m_token});
    return true;
}

void BrowserProcessController::warmUp() { start(); }

bool BrowserProcessController::openWeapon(const QUrl &url) {
    if (!allowedUrl(url)) {
        emit errorOccurred("This link cannot be opened in the Godroll.tv app window.");
        return false;
    }
    const bool newTab = std::exchange(m_openNextWeaponInNewTab, false);
    return request({{"action", "open"}, {"url", url.toString()}, {"newTab", newTab}});
}

void BrowserProcessController::toggleInventory() { request({{"action", "toggle"}}); }

void BrowserProcessController::setVisibility(bool browser, bool inventory) {
    if (m_browserVisible == browser && m_inventoryVisible == inventory) return;
    m_browserVisible = browser;
    m_inventoryVisible = inventory;
    emit visibilityChanged();
}

void BrowserProcessController::hideVisibleInventory() {
    if (m_ready && m_inventoryVisible) send({{"action", "hide-inventory"}});
}

void BrowserProcessController::hideBrowser() {
    // Hiding must never start Chromium or leave a queued open behind it.
    ++m_focusRequest;
    for (int i = m_pending.size() - 1; i >= 0; --i) {
        const auto action = m_pending[i].value("action").toString();
        if (action == "open" || action == "toggle" || action == "toggle-browser" || action.startsWith("launcher-preview"))
            m_pending.removeAt(i);
    }
    m_userRequested = false;
    setPreparingForUser(false);
    if (m_ready) send({{"action", "hide-browser"}});
}

void BrowserProcessController::toggleBrowser() {
    if (!m_ready) { request({{"action", "toggle-browser"}}); return; }
    ++m_focusRequest;
    send({{"action", "toggle-browser"}});
}

void BrowserProcessController::beginLauncherPreview() {
    const auto request = ++m_focusRequest;
#ifdef Q_OS_WIN
    m_initialForeground = quintptr(GetForegroundWindow());
#endif
    if (m_ready && LauncherSettings().value("inAppBrowser", true).toBool() &&
        (customBrowserWindowEnabled() || browserHeaderHidden())) {
        send({{"action", "launcher-preview"}, {"focusRequest", QString::number(request)},
              {"launcherPid", QCoreApplication::applicationPid()}});
        // A stalled helper must not prevent the launcher from receiving input.
        QTimer::singleShot(200, this, [this, request]() { activateLauncher(request); });
    } else {
        QTimer::singleShot(0, this, [this, request]() { activateLauncher(request); });
    }
}

void BrowserProcessController::setLauncherWindow(QWindow *window) {
    m_launcherWindow = window;
    connect(window, &QWindow::visibleChanged, this, [this](bool visible) {
        if (!visible) ++m_focusRequest;
    });
}

void BrowserProcessController::activateLauncher(quint64 request, int attempt) {
    if (request != m_focusRequest || !m_launcherWindow || !m_launcherWindow->isVisible() ||
        m_launcherWindow->property("isHiding").toBool()) return;
    bool confirmed = false;
#ifdef Q_OS_WIN
    const auto hwnd = reinterpret_cast<HWND>(m_launcherWindow->winId());
    const auto foreground = GetForegroundWindow();
    DWORD foregroundPid = 0;
    GetWindowThreadProcessId(foreground, &foregroundPid);
    // Cancel delayed activation if the user has moved to an unrelated window.
    if (foreground && foreground != hwnd && quintptr(foreground) != m_initialForeground &&
        foregroundPid != DWORD(m_process.processId())) {
        writeFocusTrace("launcher.foreground-cancelled", {{"request", qint64(request)}});
        ++m_focusRequest;
        return;
    }
    if (foreground != hwnd) {
        m_launcherWindow->raise();
        SetForegroundWindow(hwnd);
        m_launcherWindow->requestActivate();
    }
    confirmed = GetForegroundWindow() == hwnd;
#else
    m_launcherWindow->raise();
    m_launcherWindow->requestActivate();
    confirmed = m_launcherWindow->isActive();
#endif
    writeFocusTrace("launcher.foreground-result", {{"request", qint64(request)},
                    {"attempt", attempt}, {"confirmed", confirmed}});
    if (confirmed) {
        ++m_focusRequest; // Invalidate fallback timers and late acknowledgements.
    } else if (attempt < 3) {
        QTimer::singleShot(50, this, [this, request, attempt]() { activateLauncher(request, attempt + 1); });
    }
}

void BrowserProcessController::finishLauncherPreview() {
    m_openNextWeaponInNewTab = false;
    ++m_focusRequest;
    if (m_ready) send({{"action", "launcher-preview-end"}});
}

void BrowserProcessController::detachLauncherPreview() {
    ++m_focusRequest;
    if (m_ready) send({{"action", "launcher-preview-detach"}});
}

void BrowserProcessController::refreshWindowStyle() {
    // Do not start a disabled/unused browser just to apply a preference.
    // A cold host reads the saved preference when its windows are created.
    if (m_process.state() == QProcess::NotRunning || m_stopping || m_failed) return;
    const QJsonObject command{{"action", "reconfigure"}};
    if (m_ready) send(command);
    else {
        for (int i = m_pending.size() - 1; i >= 0; --i)
            if (m_pending[i]["action"] == "reconfigure") m_pending.removeAt(i);
        m_pending.prepend(command);
    }
}

void BrowserProcessController::refreshWindowAppearance() {
    if (m_process.state() == QProcess::NotRunning || m_stopping || m_failed) return;
    const QJsonObject command{{"action", "appearance"}};
    if (m_ready) send(command);
    else {
        for (int i = m_pending.size() - 1; i >= 0; --i)
            if (m_pending[i]["action"] == "appearance") m_pending.removeAt(i);
        m_pending.append(command);
    }
}

bool BrowserProcessController::request(const QJsonObject &command) {
    // A new explicit request may start a new bounded recovery cycle.
    if (m_failed && m_process.state() == QProcess::NotRunning) m_recoveryAttempt = 0;
    m_userRequested = true;
    if (!start() || m_failed || m_stopping) return false;
    if (m_ready) send(command);
    else {
        // While Chromium boots, keep the newest weapon and a single inventory
        // request. Repeated presses cannot launch multiple helpers or flood it.
        for (int i = m_pending.size() - 1; i >= 0; --i)
            if (m_pending[i]["action"] == command["action"]) m_pending.removeAt(i);
        m_pending.append(command);
        setPreparingForUser(true);
    }
    return true;
}

void BrowserProcessController::send(const QJsonObject &command) {
    writeFocusTrace("ipc.send", {{"action", command.value("action")}, {"ready", m_ready}, {"authenticated", m_authenticated}});
    if (!m_socket || !m_authenticated) return;
#ifdef Q_OS_WIN
    // Transfer the foreground permission granted by the user's shortcut/click.
    if (command.value("action") == "open" || command.value("action") == "toggle" ||
        command.value("action") == "toggle-browser")
        AllowSetForegroundWindow(DWORD(m_process.processId()));
#endif
    m_socket->write(packet(command));
}

void BrowserProcessController::receive() {
    if (!m_socket) return;
    m_input += m_socket->readAll();
    if (m_input.size() > MaxMessageBytes) { fail("The in-app browser connection was interrupted."); m_process.kill(); return; }
    while (m_input.contains('\n')) {
        const auto end = m_input.indexOf('\n');
        const auto message = QJsonDocument::fromJson(m_input.left(end)).object();
        m_input.remove(0, end + 1);
        if (!m_authenticated) {
            if (message["event"] != "hello" || message["token"].toString() != m_token) {
                m_socket->abort();
                m_input.clear();
                return;
            }
            m_authenticated = true;
            send({{"action", "prepare"}, {"launcherPid", QCoreApplication::applicationPid()}});
        } else if (message["event"] == "ready") {
            m_timeout.stop();
            m_ready = true;
            m_healthySince.start();
            writeFocusTrace("browser.ready", {{"attempt", m_recoveryAttempt}});
            setPreparingForUser(false);
            if (m_stopping) return;
            const auto pending = std::exchange(m_pending, {});
            for (const auto &command : pending) send(command);
            emit ready();
        } else if (message["event"] == "error") {
            if (!m_ready) fail(message["message"].toString());
            else emit errorOccurred(message["message"].toString());
        } else if (message["event"] == "visibility") {
            setVisibility(message["browser"].toBool(), message["inventory"].toBool());
        } else if (message["event"] == "state") {
            if (message.value("action") == "new-weapon-tab") {
                m_openNextWeaponInNewTab = true;
                if (m_launcherWindow)
                    QMetaObject::invokeMethod(m_launcherWindow, "forceShowWindow");
            }
            if (message.value("action") == "launcher-preview")
                activateLauncher(message.value("focusRequest").toString().toULongLong());
            emit stateReceived(message);
        }
    }
}

void BrowserProcessController::captureStandardError() {
    const auto output = m_process.readAllStandardError();
    if (output.isEmpty()) return;
    const auto directory = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/diagnostics";
    if (!QDir().mkpath(directory)) return;
    const auto path = directory + "/browser-stderr.log";
    // Bound disk usage across repeated crashes, retaining one previous segment.
    if (QFileInfo(path).size() + output.size() > 2 * 1024 * 1024) {
        QFile::remove(path + ".1");
        QFile::rename(path, path + ".1");
    }
    QFile file(path);
    if (file.open(QIODevice::WriteOnly | QIODevice::Append)) {
        file.write((QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs) +
                    " attempt=" + QString::number(m_recoveryAttempt) + "\n").toUtf8());
        file.write(output.right(2 * 1024 * 1024));
        file.write("\n");
    }
}

void BrowserProcessController::recover(int exitCode, QProcess::ExitStatus status) {
    writeFocusTrace("browser.exited", {{"exitCode", exitCode}, {"exitStatus", int(status)},
        {"wasReady", m_healthySince.isValid()}, {"attempt", m_recoveryAttempt}, {"timedOut", m_timedOut}, {"stopping", m_stopping}});
    const bool wasHealthy = m_healthySince.isValid() && m_healthySince.elapsed() >= 30000;
    ++m_focusRequest; // Discard delayed activation callbacks from the dead host.
    m_ready = m_authenticated = false;
    m_timeout.stop();
    m_server.close();
    if (m_socket) {
        auto *socket = m_socket.data();
        m_socket = nullptr;
        socket->disconnect(this);
        socket->abort();
        socket->deleteLater();
    }
    m_input.clear();
    setVisibility(false, false);
    if (m_stopping || m_failed) return;
    if (wasHealthy) m_recoveryAttempt = 0;
    if (m_recoveryAttempt >= 2) {
        fail("Godroll.tv Browser couldn't start after several attempts. Please try again, or turn it off in Settings to use your default browser.");
        return;
    }
    ++m_recoveryAttempt;
    writeFocusTrace("browser.recovery-scheduled", {{"attempt", m_recoveryAttempt}});
    // Pending startup commands survive. Already executed navigations are never
    // replayed (they may contain form submissions or authentication redirects).
    m_recoveryTimer.start(m_recoveryAttempt * 500);
}

void BrowserProcessController::fail(const QString &message) {
    m_recoveryTimer.stop();
    setVisibility(false, false);
    setPreparingForUser(false);
    m_ready = false;
    m_timeout.stop();
    m_pending.clear();
    if (!m_stopping && !m_failed && m_userRequested) emit errorOccurred(message);
    m_failed = true;
}

void BrowserProcessController::shutdown() {
    if (m_stopping) return;
    m_stopping = true;
    m_recoveryTimer.stop();
    setPreparingForUser(false);
    m_timeout.stop();
    m_pending.clear();
    send({{"action", "shutdown"}});
    if (m_socket) { m_socket->flush(); m_socket->disconnectFromServer(); }
    m_server.close();
}

void BrowserProcessController::setPreparingForUser(bool preparing) {
    if (m_preparingForUser == preparing) return;
    m_preparingForUser = preparing;
    emit preparingChanged(preparing);
}

int runBrowserHost(QApplication &app, const QString &server, const QString &token) {
    if (server.isEmpty() || token.isEmpty()) return 2;
#ifdef Q_OS_WIN
    OSVERSIONINFOW windowsVersion{};
    windowsVersion.dwOSVersionInfoSize = sizeof(windowsVersion);
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4996)
#endif
    // Deliberately inspect the manifested API Chromium relies on, not only Qt's
    // real OS version: their disagreement was the startup crash's root cause.
    const bool windowsVersionAvailable = GetVersionExW(&windowsVersion);
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    writeFocusTrace("browser.windows-version", {{"available", windowsVersionAvailable},
        {"major", int(windowsVersion.dwMajorVersion)}, {"minor", int(windowsVersion.dwMinorVersion)},
        {"build", int(windowsVersion.dwBuildNumber)}});
#endif
    // QPA appends an explicitly set display name to native window captions.
    // Browser windows must display the HTML title without a launcher suffix.
    // Keep applicationName unchanged for existing profile and settings paths.
    app.setApplicationDisplayName(QString());
    QFontDatabase::addApplicationFont(":/qt/qml/GodrollLauncher/resources/fonts/SpaceGrotesk.ttf");
    app.setFont(QFont("Space Grotesk"));
    app.setWindowIcon(QIcon(":/qt/qml/GodrollLauncher/resources/logo.svg"));
    app.setQuitOnLastWindowClosed(false);
    QLocalSocket socket;
    socket.setReadBufferSize(MaxMessageBytes + 1);
    QByteArray input;
    auto backends = createEmbeddedBrowserBackends();
    auto *weapons = backends.weapons.get();
    auto *inventory = backends.inventory.get();
    auto tabs = std::move(backends.tabs);
    bool tabMode = browserTabsEnabled();
    auto weaponWindow = [&]() -> AppWindowBackend * { return tabMode ? tabs.get() : weapons; };
    auto inventoryVisible = [&]() { return tabMode ? tabs->isVisible() && tabs->inventoryTabActive() : inventory->isVisible(); };
    AppWindowController weaponController(std::move(backends.weapons));
    AppWindowController inventoryController(std::move(backends.inventory));
    auto reply = [&](const QJsonObject &message) { socket.write(packet(message)); };
    QTimer visibilityReport;
    visibilityReport.setSingleShot(true);
    QObject::connect(&visibilityReport, &QTimer::timeout, &socket, [&]() {
        const bool inv = inventoryVisible();
        reply({{"event", "visibility"}, {"browser", weaponWindow()->isVisible() || inv}, {"inventory", inv}});
    });
    const auto windows = QList<AppWindowBackend *>{weapons, inventory, tabs.get()};
    for (auto *window : windows) window->setVisibilityHandler([&]() { visibilityReport.start(0); });
    tabs->setNewWeaponTabHandler([&]() {
#ifdef Q_OS_WIN
        const auto launcherPid = DWORD(app.property("browserLauncherPid").toLongLong());
        if (launcherPid) AllowSetForegroundWindow(launcherPid);
#endif
        reply({{"event", "state"}, {"action", "new-weapon-tab"}});
    });
    bool launcherPreview = false;
    QList<AppWindowBackend *> hiddenByBrowserToggle;
    QObject::connect(&app, &QGuiApplication::focusWindowChanged, &socket, [&](QWindow *) {
        if (launcherPreview && weaponWindow()->isForeground()) {
            launcherPreview = false;
            reply({{"event", "state"}, {"action", "weapon-focus"}});
        }
    });
    auto reportError = [&](const QString &message) { reply({{"event", "error"}, {"message", message}}); };
    QObject::connect(&weaponController, &AppWindowController::errorOccurred, &socket, reportError);
    QObject::connect(&inventoryController, &AppWindowController::errorOccurred, &socket, reportError);
    QObject::connect(&socket, &QLocalSocket::disconnected, &app, &QCoreApplication::quit);
    QObject::connect(&socket, &QLocalSocket::errorOccurred, &app, [&]() { app.quit(); });
    QObject::connect(&socket, &QLocalSocket::connected, &socket, [&]() {
        reply({{"event", "hello"}, {"token", token}});
    });
    QTimer prepared;
    prepared.setInterval(20);
    QObject::connect(&prepared, &QTimer::timeout, &socket, [&]() {
        if (!weapons->isLoading() && !inventory->isLoading() && !tabs->isLoading()) {
            prepared.stop();
            reply({{"event", "ready"}});
            reply({{"event", "state"}, {"weaponsVisible", weaponWindow()->isVisible()},
                   {"inventoryVisible", inventoryVisible()},
                   {"weaponsUrl", weapons->requestedUrl().toString()},
                   {"inventoryUrl", inventory->requestedUrl().toString()}});
        }
    });
    bool preparing = false;
    QObject::connect(&socket, &QLocalSocket::readyRead, &socket, [&]() {
        input += socket.readAll();
        if (input.size() > MaxMessageBytes) { app.quit(); return; }
        while (input.contains('\n')) {
            const auto end = input.indexOf('\n');
            const auto command = QJsonDocument::fromJson(input.left(end)).object();
            input.remove(0, end + 1);
            const auto action = command["action"].toString();
            writeFocusTrace("ipc.receive", {{"action", action}, {"preview", launcherPreview},
                            {"weaponsVisible", weapons->isVisible()}, {"weaponsForeground", weapons->isForeground()}});
            if (action == "shutdown") { app.quit(); return; }
            if (action == "prepare" && !preparing) {
                app.setProperty("browserLauncherPid", command.value("launcherPid").toInteger());
                preparing = true;
                auto initialize = [&]() {
                    writeFocusTrace("browser.prepare-begin");
#ifdef Q_OS_WIN
                    if (windowsVersionAvailable && windowsVersion.dwMajorVersion < 10) {
                        reportError("Godroll.tv Browser requires Windows 10 or later. If you're already using it, turn off Windows compatibility mode for the launcher and restart it.");
                        socket.flush();
                        app.quit();
                        return;
                    }
#endif
#ifdef GODROLL_TEST_SETTINGS
                    const int failCount = qEnvironmentVariableIntValue("GODROLL_TEST_BROWSER_CRASH_PREPARE_COUNT");
                    if (qEnvironmentVariableIntValue("GODROLL_BROWSER_RECOVERY_ATTEMPT") < failCount) {
                        std::fprintf(stderr, "Simulated browser initialization failure\n");
                        std::fflush(stderr);
                        std::_Exit(42);
                    }
                    if (qEnvironmentVariableIntValue("GODROLL_TEST_BROWSER_FAIL_PREPARE") == 1) {
                        reportError("The in-app browser couldn't start. Please try again.");
                        socket.flush();
                        app.quit();
                        return;
                    }
#endif
                    if (!tabMode && (!weapons->ensureWindow() || !inventory->ensureWindow())) {
                        reportError("The in-app browser couldn't start. Please try again.");
                        app.quit();
                        return;
                    }
                    // No remote page, window visibility, or focus change during warm-up.
                    if (!tabMode) {
                        weapons->navigate(QUrl("about:blank"));
                        inventory->navigate(QUrl("about:blank"));
                    }
                    if (tabMode) {
                        if (!tabs->ensureWindow()) { reportError("The browser couldn't start. Please try again."); app.quit(); return; }
                        tabs->navigate(QUrl("about:blank"));
                    }
                    writeFocusTrace("browser.prepare-created");
                    prepared.start();
                };
#ifdef GODROLL_TEST_SETTINGS
                QTimer::singleShot(qEnvironmentVariableIntValue("GODROLL_TEST_BROWSER_DELAY_MS"), &socket, initialize);
#else
                QTimer::singleShot(0, &socket, initialize);
#endif
            } else if (action == "launcher-preview") {
                launcherPreview = !(tabMode && tabs->inventoryTabActive()) && weaponWindow()->showExistingToolWindowWithoutActivation();
#ifdef Q_OS_WIN
                const auto launcherPid = DWORD(command.value("launcherPid").toInteger());
                const bool granted = launcherPid && AllowSetForegroundWindow(launcherPid);
                writeFocusTrace("preview.grant-launcher-foreground", {{"granted", granted},
                                {"launcherPid", qint64(launcherPid)}});
#endif
            } else if (action == "launcher-preview-end") {
                writeFocusTrace("preview.end", {{"preview", launcherPreview}, {"weaponsForeground", weapons->isForeground()}});
                if (launcherPreview && !weaponWindow()->isForeground()) weaponWindow()->closeWindow();
                launcherPreview = false;
            } else if (action == "launcher-preview-detach") {
                launcherPreview = false;
            } else if (action == "toggle-browser") {
                launcherPreview = false;
                if (tabMode && !tabs->hasInventoryTab()) {
                    if (tabs->ensureWindow()) {
                        tabs->openTab(QUrl("https://godroll.tv/my-inventory?source=app"), true);
                        tabs->showMaximizedAndActivate();
                    }
                    continue;
                }
                if (!tabMode && !inventory->canRestoreBrowserWindow()) {
                    inventoryController.showOrOpen();
                    continue;
                }
                const QList<AppWindowBackend *> candidates = tabMode
                    ? QList<AppWindowBackend *>{tabs.get()}
                    : QList<AppWindowBackend *>{weapons, inventory};
                QList<AppWindowBackend *> visible;
                for (auto *window : candidates)
                    if (window->isVisible()) visible.append(window);
                if (!visible.isEmpty()) {
                    hiddenByBrowserToggle = visible;
                    // Restore the previously focused window last.
                    for (auto *window : visible)
                        if (window->isForeground()) {
                            hiddenByBrowserToggle.removeOne(window);
                            hiddenByBrowserToggle.append(window);
                            break;
                        }
                    for (auto *window : visible) window->closeWindow();
                } else {
                    const auto restore = hiddenByBrowserToggle.isEmpty() ? candidates : hiddenByBrowserToggle;
                    hiddenByBrowserToggle.clear();
                    for (auto *window : restore)
                        if (candidates.contains(window) && window->canRestoreBrowserWindow())
                            window->showMaximizedAndActivate();
                }
            } else if (action == "hide-inventory") {
                if (inventoryVisible()) (tabMode ? tabs.get() : inventory)->closeWindow();
            } else if (action == "hide-browser") {
                launcherPreview = false;
                weapons->closeWindow();
                inventory->closeWindow();
                tabs->closeWindow();
            } else if (action == "appearance") {
                weapons->refreshAppearance();
                inventory->refreshAppearance();
                tabs->refreshAppearance();
            } else if (action == "reconfigure") {
                hiddenByBrowserToggle.clear();
                if (tabMode != browserTabsEnabled()) {
                    launcherPreview = false;
                    weapons->closeWindow();
                    inventory->closeWindow();
                    tabs->closeWindow();
                    tabMode = browserTabsEnabled();
                }
                // Keep the shared profile alive while replacing its pages and
                // native windows, so session cookies survive the style change.
                const bool weaponsReady = weapons->recreateWindow();
                const bool inventoryReady = inventory->recreateWindow();
                const bool tabsReady = tabs->recreateWindow();
                if (!weaponsReady || !inventoryReady || !tabsReady)
                    reportError("The browser window couldn't be updated. Please open it again.");
            } else if (action == "open") {
                launcherPreview = false;
                const QUrl url(command["url"].toString());
                if (tabMode) {
                    if (allowedUrl(url) && tabs->ensureWindow()) {
                        tabs->openTab(url, false, command.value("newTab").toBool());
                        tabs->showMaximizedAndActivate();
                    } else reportError("The weapon couldn't be opened. Please try again.");
                } else weaponController.openAppWindow(url);
            } else if (action == "toggle") {
                if (tabMode) {
                    if (tabs->isVisible() && tabs->isForeground() && tabs->inventoryTabActive()) tabs->closeWindow();
                    else if (tabs->ensureWindow()) {
                        tabs->openTab(QUrl("https://godroll.tv/my-inventory?source=app"), true);
                        tabs->showMaximizedAndActivate();
                    } else reportError("My Inventory couldn't be opened. Please try again.");
                } else inventoryController.toggle();
            }
            const auto focusRequest = command.value("focusRequest");
            QTimer::singleShot(0, &socket, [&, action, focusRequest]() {
                reply({{"event", "state"}, {"action", action}, {"weaponsVisible", weaponWindow()->isVisible()},
                       {"focusRequest", focusRequest},
                       {"inventoryVisible", inventoryVisible()},
                       {"weaponsUrl", weapons->requestedUrl().toString()},
                       {"inventoryUrl", inventory->requestedUrl().toString()}});
            });
        }
    });
    socket.connectToServer(server);
    const int result = app.exec();
    for (auto *window : windows) window->setVisibilityHandler({});
    return result;
}
