#ifndef APPWINDOWCONTROLLER_H
#define APPWINDOWCONTROLLER_H

#include <QObject>
#include <QUrl>
#include <functional>
#include <memory>

// One owned web view, rather than an external Chrome process.
class AppWindowBackend {
public:
    virtual ~AppWindowBackend() = default;
    virtual bool ensureWindow() = 0;
    virtual QUrl currentUrl() const = 0;
    virtual QUrl requestedUrl() const = 0;
    virtual bool isLoading() const = 0;
    virtual bool isVisible() const = 0;
    virtual bool isForeground() const = 0;
    virtual void closeWindow() = 0;
    virtual void navigate(const QUrl &url) = 0;
    virtual void showMaximizedAndActivate() = 0;
    virtual bool recreateWindow() { return true; }
    virtual void refreshAppearance() {}
    virtual bool showExistingToolWindowWithoutActivation() { return false; }
    virtual void openTab(const QUrl &url, bool inventory, bool forceNew = false) { Q_UNUSED(inventory); Q_UNUSED(forceNew); navigate(url); }
    virtual bool inventoryTabActive() const { return false; }
    virtual bool hasInventoryTab() const { return false; }
    virtual bool canRestoreBrowserWindow() const { return false; }
    virtual void setNewWeaponTabHandler(std::function<void()> handler) { Q_UNUSED(handler); }
    virtual void setVisibilityHandler(std::function<void()> handler) { Q_UNUSED(handler); }
};

class AppWindowController : public QObject {
    Q_OBJECT
public:
    explicit AppWindowController(std::unique_ptr<AppWindowBackend> backend,
                                 QObject *parent = nullptr);
    bool openAppWindow(const QUrl &url);
    void handleInventoryShortcut(bool inAppBrowser,
                                 const std::function<void(const QUrl &)> &openExternal);
    Q_INVOKABLE void showOrOpen();
    Q_INVOKABLE void toggle();

signals:
    void errorOccurred(const QString &message);

private:
    std::unique_ptr<AppWindowBackend> m_backend;
};

#endif
