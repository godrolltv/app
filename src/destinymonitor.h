#pragma once
#include <QObject>
#include <QFutureWatcher>
#include <QTimer>

// Only reads the OS process list and top-level window captions.
bool isDestiny2Running();

class DestinyMonitor : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY changed)
    Q_PROPERTY(bool allowLauncherShortcut READ allowLauncherShortcut WRITE setAllowLauncherShortcut NOTIFY changed)
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(bool supported READ supported CONSTANT)
public:
    explicit DestinyMonitor(QObject *parent = nullptr);
    bool enabled() const { return m_enabled; }
    bool allowLauncherShortcut() const { return m_allowLauncherShortcut; }
    void setAllowLauncherShortcut(bool allow);
    bool running() const { return m_running; }
    bool supported() const;
    bool shortcutsPaused() const { return supported() && m_enabled && !m_running; }
    void setEnabled(bool enabled);
signals:
    void changed();
private:
    void refresh();
    bool m_enabled = false;
    bool m_allowLauncherShortcut = false;
    bool m_running = false;
    QTimer m_timer;
    QFutureWatcher<bool> m_check;
};
