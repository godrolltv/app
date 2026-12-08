#pragma once

#include <QPainter>
#include <QPixmap>
#include <QWidget>
#include <utility>
#include <functional>
#include <QTimer>

// Animate a single captured frame, never Chromium's native window geometry.
class BrowserVisibilityOverlay final : public QWidget {
public:
    BrowserVisibilityOverlay(QWidget *owner, QPixmap snapshot)
        : QWidget(owner),
          m_snapshot(std::move(snapshot)) {
        setObjectName("browserVisibilityOverlay");
        setAttribute(Qt::WA_NoSystemBackground);
        setFocusPolicy(Qt::NoFocus);
        setGeometry(owner->rect());
    }

    void setProgress(qreal progress) {
        m_progress = qBound(0.0, progress, 1.0);
        // Alpha is applied once, by the containing native browser window.
        m_opacity = 1.0;
        update();
    }

    std::function<void(const char *)> trace;
    std::function<void()> firstFrameReady;
    qreal requestedPaintOpacity() const { return m_opacity; }
    qreal lastPaintedOpacity() const { return m_lastPaintedOpacity; }

protected:
    bool event(QEvent *event) override {
        const bool result = QWidget::event(event);
        if (trace) {
            if (event->type() == QEvent::Show) trace("overlay.show");
            if (event->type() == QEvent::Hide) trace("overlay.hide");
            if (event->type() == QEvent::Expose) trace("overlay.expose");
        }
        return result;
    }

    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        // Scale and alpha share one frame; the user's opacity is the ceiling.
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.fillRect(rect(), Qt::transparent);
        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
        painter.setOpacity(m_opacity);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        const qreal scale = 0.95 + 0.05 * m_progress;
        const QSizeF size = QSizeF(this->size()) * scale;
        const QRectF destination(QPointF((width() - size.width()) / 2,
                                        (height() - size.height()) / 2), size);
        painter.drawPixmap(destination, m_snapshot, QRectF(m_snapshot.rect()));
        painter.end();
        m_lastPaintedOpacity = m_opacity;
        if (trace) trace("overlay.paint-complete");
        if (!m_firstFrameQueued) {
            m_firstFrameQueued = true;
            // Run after the paint event returns and Qt flushes its backing store,
            // never from inside paintEvent or merely after show()/repaint().
            QTimer::singleShot(0, this, [this]() {
                if (firstFrameReady) firstFrameReady();
            });
        }
    }

private:
    QPixmap m_snapshot;
    qreal m_progress = 0;
    qreal m_opacity = 0;
    qreal m_lastPaintedOpacity = 0;
    bool m_firstFrameQueued = false;
};
