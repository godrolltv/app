#ifndef TRAYICON_H
#define TRAYICON_H

#include <QObject>
#include <QSystemTrayIcon>
#include <QMenu>
#include <QAction>
#include <QPointer>
#include <functional>

class QWindow;
class QTimer;
class QLabel;

class TrayIcon : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool startupEnabled READ startupEnabled WRITE setStartupEnabledFromUi NOTIFY startupEnabledChanged)

public:
    explicit TrayIcon(QObject *parent = nullptr);
    ~TrayIcon();

    void show();
    void hide();
    void setHotkeyStatus(const QString &shortcut, bool registered);
    void setAppWindowHotkeyStatus(const QString &shortcut, bool registered);
    void showAppWindowError(const QString &message);
    void showHotkeyError(const QString &message);
    void showUpdateError(const QString &message);
    void setHotkeyValidator(const std::function<bool(const QString &, QString &)> &validator);
    void setMainWindow(QWindow *window);
    void setBootComplete(bool complete);
    void setUpdateChecking(bool checking);
    void setPreferPwaMode(bool enabled);
    bool isBootComplete() const { return m_bootComplete; }
    bool startupEnabled() const { return m_startupAction->isChecked(); }
    void setStartupEnabledFromUi(bool enabled) { m_startupAction->setChecked(enabled); }

signals:
    void showHideRequested();
    void forceShowRequested();
    void exitRequested();
    void checkForUpdatesRequested();
    void settingsRequested();
    void inventoryRequested();
    void startupEnabledChanged();
    void autoRefreshToggled(bool checked);
    void preferPwaModeToggled(bool checked);
    void hotkeyChangeRequested(const QString &shortcut);
    void hotkeyEditorRequested();
    void appWindowHotkeyEditorRequested();
    void hotkeyEditingStarted();
    void hotkeyEditingFinished();

private slots:
    void onActivated(QSystemTrayIcon::ActivationReason reason);
    void onStartupToggled(bool checked);
    void onChangeHotkeyRequested();

private:
    bool eventFilter(QObject *watched, QEvent *event) override;
    bool isStartupEnabled() const;
    void setStartupEnabled(bool enabled);
    QString getExecutablePath() const;
    void initializeStartup();

    QSystemTrayIcon *m_trayIcon;
    QMenu *m_menu;
    QAction *m_showAction;
    QAction *m_settingsAction;
    QAction *m_inventoryAction;
    QAction *m_startupAction;
    QAction *m_autoRefreshAction;
    QAction *m_preferPwaAction;
    QAction *m_hotkeyAction;
    QAction *m_appWindowHotkeyAction;
    QAction *m_checkUpdatesAction;
    QAction *m_exitAction;
    QTimer *m_tooltipTimer;
    QLabel *m_menuTooltip;
    QPointer<QAction> m_hoveredAction;
    QString m_currentShortcut;
    bool m_bootComplete = false;
    bool m_updateChecking = false;
    QPointer<QWindow> m_mainWindow;
    std::function<bool(const QString &, QString &)> m_hotkeyValidator;
};

#endif // TRAYICON_H
