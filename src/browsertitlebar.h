#pragma once

#include <QWidget>
#include <functional>

QWidget *createBrowserCloseButton(QWidget *owner);
class QAbstractButton;
QAbstractButton *createBrowserCloseAllButton(QWidget *parent);

class BrowserTitleBar : public QWidget {
public:
    enum class ControlPlacement { WindowsRight, MacLeft };
    explicit BrowserTitleBar(QWidget *window, ControlPlacement placement = platformPlacement());
    static ControlPlacement platformPlacement();
    void setPageTitle(const QString &title);
    void setCloseButtonVisible(bool visible);
    void setCloseHandler(std::function<void()> handler, const QString &label);
    void setMaximizeHandler(std::function<void()> handler);
    void setBeforeMoveHandler(std::function<void()> handler);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void toggleMaximized();
    void updateBrand();
    QWidget *m_owner;
    QWidget *m_brand;
    QWidget *m_controls;
    QWidget *m_maximize;
    QString m_title = QStringLiteral("Godroll.tv");
    std::function<void()> m_maximizeHandler;
    std::function<void()> m_beforeMoveHandler;
    std::function<void()> m_closeHandler;
    ControlPlacement m_placement;
    QPointF m_dragOrigin;
    bool m_dragCandidate = false;
};
