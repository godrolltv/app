#pragma once

#include "bootsplashvisual.h"
#include <QWidget>
#include <QTimer>
#include <QScreen>
#include <QCursor>
#include <QGuiApplication>
#include <QCloseEvent>
#include <QStyle>
#include <QWindow>

class BrowserPreparingWindow final : public QWidget {
public:
    BrowserPreparingWindow() : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint), m_background(bootSplashVisual()) {
        setObjectName("browserPreparingWindow");
        setWindowTitle("Godroll.tv");
        setAccessibleName("Getting Godroll.tv browser ready");
        setAttribute(Qt::WA_TranslucentBackground);
        setFixedSize(m_background.size());
        m_dots.setInterval(350);
        m_dots.setObjectName("browserPreparingDots");
        m_dots.setParent(this);
        connect(&m_dots, &QTimer::timeout, this, [this]() { m_phase = (m_phase + 1) % 3; update(); });
    }

    void present(QWindow *owner = nullptr) {
        // This is a temporary status layer, not another independent app window.
        winId();
        windowHandle()->setTransientParent(owner && owner->isVisible() ? owner : nullptr);
        if (!isVisible()) {
            auto *display = owner && owner->isVisible() ? owner->screen() : QGuiApplication::screenAt(QCursor::pos());
            if (!display) display = QGuiApplication::primaryScreen();
            if (display) {
                const QRect area = display->availableGeometry();
                const QPoint center = owner && owner->isVisible() ? owner->geometry().center() : area.center();
                const QPoint desired = center - rect().center();
                move(qBound(area.left(), desired.x(), qMax(area.left(), area.right() - width() + 1)),
                     qBound(area.top(), desired.y(), qMax(area.top(), area.bottom() - height() + 1)));
            }
            m_phase = 0;
            show();
        }
        raise();
        activateWindow();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.drawPixmap(0, 0, m_background);
        painter.setRenderHint(QPainter::TextAntialiasing);
        painter.setFont(QFont("Space Grotesk", 10));
        painter.setPen(QColor("#a8a8a8"));
        const QFontMetricsF metrics(painter.font());
        const QString label = accessibleName();
        const qreal textWidth = metrics.horizontalAdvance(label);
        const qreal dotWidth = metrics.horizontalAdvance(".");
        const qreal left = (width() - textWidth - 3 * dotWidth) / 2;
        const qreal baseline = 126 + (34 - metrics.height()) / 2 + metrics.ascent();
        painter.drawText(QPointF(left, baseline), label);
        // Reserve all three positions so the label never moves between phases.
        for (int i = 0; i <= m_phase; ++i)
            painter.drawText(QPointF(left + textWidth + i * dotWidth, baseline), ".");
    }
    void showEvent(QShowEvent *event) override {
        QWidget::showEvent(event);
        if (style()->styleHint(QStyle::SH_Widget_Animate, nullptr, this)) m_dots.start();
        else { m_phase = 2; update(); }
    }
    void hideEvent(QHideEvent *event) override { m_dots.stop(); QWidget::hideEvent(event); }
    void closeEvent(QCloseEvent *event) override {
        // Dismiss only this status window; never quit the launcher during warm-up.
        event->accept();
    }

private:
    QPixmap m_background;
    QTimer m_dots;
    int m_phase = 0;
};
