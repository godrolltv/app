#pragma once

#include <QObject>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPointer>
#include <QProcess>
#include <QTimer>
#include <QUrl>

class QApplication;

// The launcher never creates a WebEngine object. All Chromium work, including
// first initialization, runs in an asynchronously started GUI helper process.
class BrowserProcessController : public QObject {
    Q_OBJECT
public:
    explicit BrowserProcessController(QObject *parent = nullptr);
    ~BrowserProcessController() override;
    void warmUp();
    bool openWeapon(const QUrl &url);
    void toggleInventory();
    bool isReady() const { return m_ready; }
    bool isPreparingForUser() const { return m_preparingForUser; }
    qint64 processId() const { return m_process.processId(); }
    void shutdown();

signals:
    void ready();
    void preparingChanged(bool preparing);
    void errorOccurred(const QString &message);
    void stateReceived(const QJsonObject &state);

private:
    bool start();
    bool request(const QJsonObject &command);
    void send(const QJsonObject &command);
    void receive();
    void fail(const QString &message);
    void setPreparingForUser(bool preparing);
    QProcess m_process;
    QLocalServer m_server;
    QPointer<QLocalSocket> m_socket;
    QTimer m_timeout;
    QList<QJsonObject> m_pending;
    QByteArray m_input;
    QString m_token;
    bool m_authenticated = false;
    bool m_ready = false;
    bool m_stopping = false;
    bool m_failed = false;
    bool m_userRequested = false;
    bool m_preparingForUser = false;
#ifdef Q_OS_WIN
    void *m_job = nullptr;
#endif
};

int runBrowserHost(QApplication &app, const QString &server, const QString &token);
