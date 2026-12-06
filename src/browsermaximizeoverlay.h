#pragma once

#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QWidget>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QTimer>
#include <functional>
#include <utility>

// The old frame fades at its original size over the already-resized browser.
// Snapshot pixels are never stretched to match a different aspect ratio.
class BrowserMaximizeOverlay final : public QWidget {
public:
    BrowserMaximizeOverlay(QWidget *owner, QPixmap snapshot, const QRect &bounds)
        : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus),
          m_snapshot(std::move(snapshot)) {
        setObjectName("browserMaximizeOverlay");
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setFocusPolicy(Qt::NoFocus);
        setGeometry(bounds);
    }

    void setFrame(const QRect &frame) {
        m_frame = frame;
        update();
    }
    QRect frame() const { return m_frame; }
    void setFadeProgress(qreal progress) {
        m_snapshotOpacity = 1.0 - qBound(0.0, progress, 1.0);
        update();
    }
    std::function<void()> finishRequested;

protected:
    void mousePressEvent(QMouseEvent *event) override {
        event->accept();
        // The callback destroys this layer; defer it until input dispatch ends.
        if (finishRequested) QTimer::singleShot(0, parentWidget(), finishRequested);
    }
    void mouseDoubleClickEvent(QMouseEvent *event) override { mousePressEvent(event); }
    void mouseReleaseEvent(QMouseEvent *event) override { event->accept(); }
    void mouseMoveEvent(QMouseEvent *event) override { event->accept(); }
    void wheelEvent(QWheelEvent *event) override { event->accept(); }
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        // Alpha zero is click-through on Windows, even without the transparent
        // input flag. Cover the canvas with the smallest nonzero alpha instead.
        painter.fillRect(rect(), QColor(0, 0, 0, 1));
        painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        const QRectF destination(m_frame.translated(-geometry().topLeft()));
        QPainterPath outline;
        outline.addRoundedRect(destination, 8, 8);
        painter.setClipPath(outline);
        painter.setOpacity(m_snapshotOpacity);
        painter.drawPixmap(destination.topLeft(), m_snapshot);
    }

private:
    QPixmap m_snapshot;
    QRect m_frame;
    qreal m_snapshotOpacity = 1.0;
};
