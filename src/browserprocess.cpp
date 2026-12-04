#include "browserprocess.h"
#include "embeddedbrowserwindow.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QFontDatabase>
#include <QIcon>
#include <QJsonDocument>
#include <QUuid>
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
    m_process.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    m_process.setStandardOutputFile(QProcess::nullDevice());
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
                }
                socket->deleteLater();
            });
        }
    });
    connect(&m_timeout, &QTimer::timeout, this, [this]() {
        fail("The in-app browser is taking too long to start. Please try again.");
        m_process.kill();
    });
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            fail("The in-app browser couldn't start. Please try again or use your browser.");
    });
    connect(&m_process, &QProcess::finished, this, [this](int, QProcess::ExitStatus) {
#ifdef Q_OS_WIN
        if (m_job) { CloseHandle(m_job); m_job = nullptr; }
#endif
        if (!m_stopping)
            fail("The in-app browser closed unexpectedly. Open it again to retry.");
        m_ready = false;
        m_timeout.stop();
        m_server.close();
        if (m_socket) m_socket->abort();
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
    if (m_process.state() != QProcess::NotRunning) return !m_failed;
    if (m_socket) { auto *socket = m_socket.data(); socket->abort(); socket->deleteLater(); m_socket = nullptr; }
    m_server.close();
    m_input.clear();
    m_authenticated = m_ready = m_stopping = m_failed = false;
    m_token = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString name = "godroll-browser-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!m_server.listen(name)) {
        fail("The in-app browser couldn't connect to the launcher. Please try again.");
        return false;
    }
    m_timeout.start();
    m_process.start(QCoreApplication::applicationFilePath(), {"--browser-host", name, m_token});
    return true;
}

void BrowserProcessController::warmUp() { start(); }

bool BrowserProcessController::openWeapon(const QUrl &url) {
    if (!allowedUrl(url)) {
        emit errorOccurred("This link cannot be opened in the Godroll.tv app window.");
        return false;
    }
    return request({{"action", "open"}, {"url", url.toString()}});
}

void BrowserProcessController::toggleInventory() { request({{"action", "toggle"}}); }

bool BrowserProcessController::request(const QJsonObject &command) {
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
    if (!m_socket || !m_authenticated) return;
#ifdef Q_OS_WIN
    // Transfer the foreground permission granted by the user's shortcut/click.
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
            send({{"action", "prepare"}});
        } else if (message["event"] == "ready") {
            m_timeout.stop();
            m_ready = true;
            setPreparingForUser(false);
            if (m_stopping) return;
            const auto pending = std::exchange(m_pending, {});
            for (const auto &command : pending) send(command);
            emit ready();
        } else if (message["event"] == "error") {
            if (!m_ready) fail(message["message"].toString());
            else emit errorOccurred(message["message"].toString());
        } else if (message["event"] == "state") {
            emit stateReceived(message);
        }
    }
}

void BrowserProcessController::fail(const QString &message) {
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
    AppWindowController weaponController(std::move(backends.weapons));
    AppWindowController inventoryController(std::move(backends.inventory));
    auto reply = [&](const QJsonObject &message) { socket.write(packet(message)); };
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
        if (!weapons->isLoading() && !inventory->isLoading()) {
            prepared.stop();
            reply({{"event", "ready"}});
            reply({{"event", "state"}, {"weaponsVisible", weapons->isVisible()},
                   {"inventoryVisible", inventory->isVisible()},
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
            if (action == "shutdown") { app.quit(); return; }
            if (action == "prepare" && !preparing) {
                preparing = true;
                auto initialize = [&]() {
#ifdef GODROLL_TEST_SETTINGS
                    if (qEnvironmentVariableIntValue("GODROLL_TEST_BROWSER_FAIL_PREPARE") == 1) {
                        reportError("The in-app browser couldn't start. Please try again.");
                        socket.flush();
                        app.quit();
                        return;
                    }
#endif
                    if (!weapons->ensureWindow() || !inventory->ensureWindow()) {
                        reportError("The in-app browser couldn't start. Please try again.");
                        app.quit();
                        return;
                    }
                    // No remote page, window visibility, or focus change during warm-up.
                    weapons->navigate(QUrl("about:blank"));
                    inventory->navigate(QUrl("about:blank"));
                    prepared.start();
                };
#ifdef GODROLL_TEST_SETTINGS
                QTimer::singleShot(qEnvironmentVariableIntValue("GODROLL_TEST_BROWSER_DELAY_MS"), &socket, initialize);
#else
                QTimer::singleShot(0, &socket, initialize);
#endif
            } else if (action == "open") {
                weaponController.openAppWindow(QUrl(command["url"].toString()));
            } else if (action == "toggle") {
                inventoryController.toggle();
            }
            QTimer::singleShot(0, &socket, [&, action]() {
                reply({{"event", "state"}, {"action", action}, {"weaponsVisible", weapons->isVisible()},
                       {"inventoryVisible", inventory->isVisible()},
                       {"weaponsUrl", weapons->requestedUrl().toString()},
                       {"inventoryUrl", inventory->requestedUrl().toString()}});
            });
        }
    });
    socket.connectToServer(server);
    return app.exec();
}
