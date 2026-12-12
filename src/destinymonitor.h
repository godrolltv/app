#pragma once
#include <QObject>
#include <QFutureWatcher>
#include <QTimer>

#include <QSet>
#include <functional>

class DestinyMonitor : public QObject {
    Q_OBJECT
    Q_PROPERTY(int mode READ mode WRITE setMode NOTIFY changed)
    Q_PROPERTY(bool allowLauncherShortcut READ allowLauncherShortcut WRITE setAllowLauncherShortcut NOTIFY changed)
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(bool supported READ supported CONSTANT)
public:
    enum Mode { Always, GameRunning, GameFocused };
    explicit DestinyMonitor(std::function<qint64()> browserPid = {},
                            std::function<quint32()> foregroundPid = {});
    int mode() const { return m_mode; }
    void setMode(int mode);
    bool allowLauncherShortcut() const { return m_allowLauncherShortcut; }
    void setAllowLauncherShortcut(bool allow);
    bool running() const { return !m_gamePids.isEmpty(); }
    bool supported() const;
    Q_INVOKABLE bool shortcutsPaused() const;
    bool registrationPaused() const { return m_paused; }
    bool focusedMode() const { return m_mode == GameFocused; }
signals:
    void changed();
private:
    void refresh();
    void updateTimers();
    void checkFocus();
    int m_mode = Always;
    std::function<qint64()> m_browserPid;
    std::function<quint32()> m_foregroundPid;
    QSet<quint32> m_gamePids;
    bool m_allowLauncherShortcut = false;
    bool m_paused = false;
    QTimer m_focusTimer;
    QTimer m_timer;
    QFutureWatcher<QSet<quint32>> m_check;
};
