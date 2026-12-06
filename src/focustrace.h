#pragma once

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QStandardPaths>
#include <QWindow>
#include <QWidget>
#ifdef Q_OS_WIN
#include <Windows.h>
#endif

inline void writeFocusTrace(const QString &event, QJsonObject details = {}) {
    details["event"] = event;
    details["time"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    details["pid"] = QCoreApplication::applicationPid();
    details["applicationState"] = int(QGuiApplication::applicationState());
    auto *focused = QGuiApplication::focusWindow();
    details["focusWindow"] = focused ? focused->objectName() : QString();
    details["focusWindowClass"] = focused ? focused->metaObject()->className() : "";
#ifdef Q_OS_WIN
    const auto foreground = GetForegroundWindow();
    DWORD pid = 0;
    GetWindowThreadProcessId(foreground, &pid);
    details["foregroundHwnd"] = QString::number(quintptr(foreground), 16);
    details["foregroundPid"] = qint64(pid);
    if (focused) details["qtFocusHwnd"] = QString::number(quintptr(focused->winId()), 16);
#endif
    const auto directory = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/diagnostics";
    if (!QDir().mkpath(directory)) return;
    QFile file(directory + "/focus-" + QString::number(QCoreApplication::applicationPid()) + ".jsonl");
    if (file.size() > 8 * 1024 * 1024) return;
    if (file.open(QIODevice::WriteOnly | QIODevice::Append))
        file.write(QJsonDocument(details).toJson(QJsonDocument::Compact) + '\n');
}

class FocusTrace final : public QObject {
    Q_OBJECT
public:
    explicit FocusTrace(QObject *parent = nullptr) : QObject(parent) {}
    Q_INVOKABLE void record(const QString &event, const QVariantMap &details) {
        writeFocusTrace(event, QJsonObject::fromVariantMap(details));
    }
protected:
    bool eventFilter(QObject *target, QEvent *event) override {
        bool escape = false;
        if (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease ||
            event->type() == QEvent::ShortcutOverride)
            escape = static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape;
        const bool windowEvent = (qobject_cast<QWindow *>(target) ||
            (qobject_cast<QWidget *>(target) && qobject_cast<QWidget *>(target)->isWindow())) &&
            (event->type() == QEvent::WindowActivate || event->type() == QEvent::WindowDeactivate ||
             event->type() == QEvent::Show || event->type() == QEvent::Hide || event->type() == QEvent::Close);
        if (escape || windowEvent) {
            QJsonObject details{{"type", int(event->type())}, {"target", target->objectName()},
                {"class", target->metaObject()->className()}, {"acceptedBeforeDelivery", event->isAccepted()}};
            if (escape) details["autoRepeat"] = static_cast<QKeyEvent *>(event)->isAutoRepeat();
            writeFocusTrace(escape ? "native.escape" : "native.window", details);
        }
        return false;
    }
};
