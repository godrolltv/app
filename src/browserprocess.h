#pragma once

#include <QObject>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPointer>
#include <QProcess>
#include <QTimer>
#include <QUrl>
#include <QElapsedTimer>

class QApplication;
class QWindow;

// The launcher never creates a WebEngine object. All Chromium work, including
// first initialization, runs in an asynchronously started GUI helper process.
class BrowserProcessController : public QObject {
    Q_OBJECT
public:
    explicit BrowserProcessController(QObject *parent = nullptr);
    ~BrowserProcessController() override;
    void warmUp();
    void setLauncherWindow(QWindow *window);
    bool openWeapon(const QUrl &url);
    void toggleInventory();
    void hideBrowser();
    void hideVisibleInventory();
    bool browserVisible() const { return m_browserVisible; }
    bool inventoryVisible() const { return m_inventoryVisible; }
    void toggleBrowser();
public slots:
    void beginLauncherPreview();
    void finishLauncherPreview();
public:
    void detachLauncherPreview();
    void refreshWindowStyle();
    void refreshWindowAppearance();
    bool isReady() const { return m_ready; }
    bool isPreparingForUser() const { return m_preparingForUser; }
    qint64 processId() const { return m_process.processId(); }
    void shutdown();

signals:
    void ready();
    void visibilityChanged();
    void preparingChanged(bool preparing);
    void errorOccurred(const QString &message);
    void stateReceived(const QJsonObject &state);

private:
    bool start();
    void setVisibility(bool browser, bool inventory);
    bool m_browserVisible = false;
    bool m_inventoryVisible = false;
    bool request(const QJsonObject &command);
    void send(const QJsonObject &command);
    void receive();
    void fail(const QString &message);
    void recover(int exitCode, QProcess::ExitStatus status);
    void captureStandardError();
    void setPreparingForUser(bool preparing);
    void activateLauncher(quint64 request, int attempt = 0);
    QPointer<QWindow> m_launcherWindow;
    quint64 m_focusRequest = 0;
    quintptr m_initialForeground = 0;
    QProcess m_process;
    QLocalServer m_server;
    QPointer<QLocalSocket> m_socket;
    QTimer m_timeout;
    QTimer m_recoveryTimer;
    QElapsedTimer m_healthySince;
    int m_recoveryAttempt = 0;
    bool m_timedOut = false;
    QList<QJsonObject> m_pending;
    QByteArray m_input;
    QString m_token;
    bool m_authenticated = false;
    bool m_ready = false;
    bool m_stopping = false;
    bool m_failed = false;
    bool m_userRequested = false;
    bool m_preparingForUser = false;
    bool m_openNextWeaponInNewTab = false;
#ifdef Q_OS_WIN
    void *m_job = nullptr;
#endif
};

int runBrowserHost(QApplication &app, const QString &server, const QString &token);
