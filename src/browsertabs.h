#pragma once
#include "browsercolors.h"

#include "browsercontextmenu.h"
#include <QTabBar>
#include <QPainter>
#include <QPainterPath>
#include <QToolButton>
#include <QMouseEvent>
#include <QVariantAnimation>
#include <QStylePainter>
#include <QStyleOptionToolButton>
#include <QFocusEvent>
#include <QApplication>
#include <QTimer>
#include <QElapsedTimer>
#include <QHash>
#include <QContextMenuEvent>

class BrowserTabCloseButton final : public QToolButton {
public:
    using QToolButton::QToolButton;
protected:
    void paintEvent(QPaintEvent *) override {
        QStylePainter painter(this);
        painter.setOpacity(property("reveal").toReal() * (0.75 + 0.25 * property("selection").toReal()));
        QStyleOptionToolButton option;
        initStyleOption(&option);
        painter.drawComplexControl(QStyle::CC_ToolButton, option);
    }
};

// The bottom corners flare into the page, like a browser's tab strip.
class BrowserTabs final : public QTabBar {
public:
    std::function<void()> surfaceChanged;
    std::function<void(int, const QPoint &)> contextMenuRequested;
    QRegion surfaceRegion() const {
        QRegion region;
        for (int i = 0; i < count(); ++i)
            region |= QRegion(tabShape(i).toFillPolygon().toPolygon());
        for (auto *button : findChildren<QToolButton *>(QString(), Qt::FindDirectChildrenOnly))
            if (button->isVisible() && button->objectName() != "browserTabClose") region |= button->geometry();
        if (count() > 1 && tabData(0).toBool()) region |= QRect(tabRect(0).right(), 9, 1, height() - 18);
        return region.intersected(rect());
    }
    explicit BrowserTabs(QWidget *parent = nullptr) : QTabBar(parent) {
        setObjectName("browserTabs");
        setExpanding(false);
        // Drag painting is owned here; Qt's movable-tab overlay paints the
        // native label again on top of our custom tab surface.
        setMovable(false);
        setUsesScrollButtons(true);
        setElideMode(Qt::ElideRight);
        setDrawBase(false);
        setMouseTracking(true);
        setFixedHeight(38);
        m_reorderAnimation.setDuration(170);
        m_reorderAnimation.setParent(this);
        m_reorderAnimation.setObjectName("browserTabReorderAnimation");
        m_reorderAnimation.setEasingCurve(QEasingCurve::OutCubic);
        connect(&m_reorderAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
            m_reorderProgress = value.toReal();
            update();
        });
        m_loadingClock.start();
        m_loadingTimer.setInterval(16);
        connect(&m_loadingTimer, &QTimer::timeout, this, [this]() {
            bool loading = false;
            for (int i = 0; i < count(); ++i) loading |= isTabLoading(i);
            if (!loading || !isVisible()) m_loadingTimer.stop();
            else update();
        });
        connect(this, &QTabBar::currentChanged, this, [this]() { updateCloseButtons(); });
        setTransparentBackground(false);
    }
    void setTransparentBackground(bool transparent) {
        m_transparentBackground = transparent;
        setStyleSheet(QString("QTabBar { background: %1; } QToolButton { border: 0; border-radius: 4px; background: #252525; } QToolButton:hover { background: #444444; }")
            .arg(transparent ? QStringLiteral("transparent") : browserThemeBackground().color().name()));
        update();
    }
    bool isTabLoading(int index) const {
        auto *button = tabButton(index, QTabBar::RightSide);
        return button && button->property("tabLoading").toBool();
    }
    void setPageBackground(int index, const QColor &color) {
        auto *button = tabButton(index, QTabBar::RightSide);
        if (!button || button->property("pageBackground").value<QColor>() == color) return;
        button->setProperty("pageBackground", color);
        update();
    }
    void setTabLoading(int index, bool loading) {
        if (auto *button = tabButton(index, QTabBar::RightSide)) button->setProperty("tabLoading", loading);
        if (loading && isVisible()) m_loadingTimer.start();
        update();
    }
    void setTabClosable(int index, bool closable) {
        if (auto *button = tabButton(index, QTabBar::RightSide)) button->setEnabled(closable);
        updateCloseButtons();
        update();
    }
    void addCloseButton(int index, std::function<void()> close) {
        auto *button = new BrowserTabCloseButton(this);
        button->setObjectName("browserTabClose");
        button->setIcon(browserMenuIcon("x"));
        button->setIconSize(QSize(12, 12));
        button->setFixedSize(22, 22);
        button->setFixedWidth(0);
        button->setFocusPolicy(Qt::NoFocus);
        button->setToolTip("Close tab");
        button->setAccessibleName("Close tab");
        connect(button, &QToolButton::clicked, this, std::move(close));
        setTabButton(index, QTabBar::RightSide, button);
        button->setProperty("selection", currentIndex() == index ? 1.0 : 0.0);
        auto *selection = new QVariantAnimation(button);
        selection->setObjectName("tabSelectionAnimation");
        selection->setDuration(160);
        selection->setEasingCurve(QEasingCurve::OutCubic);
        connect(selection, &QVariantAnimation::valueChanged, this, [this, button](const QVariant &value) {
            button->setProperty("selection", value);
            update();
        });
        auto *animation = new QVariantAnimation(button);
        animation->setObjectName("tabCloseHoverAnimation");
        animation->setDuration(120);
        animation->setEasingCurve(QEasingCurve::OutCubic);
        connect(animation, &QVariantAnimation::valueChanged, button, [this, button](const QVariant &value) {
            const qreal amount = value.toReal();
            button->setProperty("reveal", amount);
            button->setFixedWidth(qRound(22 * amount));
            button->update();
            update();
        });
    }
    void animateSelection() {
        for (int i = 0; i < count(); ++i) {
            auto *button = tabButton(i, QTabBar::RightSide);
            if (!button) continue;
            auto *animation = button->findChild<QVariantAnimation *>("tabSelectionAnimation");
            const qreal target = i == currentIndex() ? 1.0 : 0.0;
            if (!animation || (animation->state() == QAbstractAnimation::Running && animation->endValue().toReal() == target)) continue;
            animation->stop();
            if (qFuzzyCompare(button->property("selection").toReal() + 1, target + 1)) continue;
            animation->setStartValue(button->property("selection"));
            animation->setEndValue(target);
            animation->start();
        }
    }
protected:
    void showEvent(QShowEvent *event) override {
        QTabBar::showEvent(event);
        for (int i = 0; i < count(); ++i) if (isTabLoading(i)) { m_loadingTimer.start(); break; }
    }
    QSize tabSizeHint(int) const override {
        return QSize(210, 38);
    }
    QSize minimumTabSizeHint(int) const override { return QSize(130, 38); }
    void mouseMoveEvent(QMouseEvent *event) override {
        if (m_pressedIndex >= 0 && !event->buttons().testFlag(Qt::LeftButton)) finishDrag();
        if (m_pressedIndex >= 0 && event->buttons().testFlag(Qt::LeftButton)) {
            if (!m_dragging && (event->position().toPoint() - m_pressPosition).manhattanLength() >= QApplication::startDragDistance()) {
                m_dragging = true;
                grabMouse();
            }
            if (m_dragging) {
                const int first = count() && tabData(0).toBool() ? 1 : 0;
                const int minimum = first < count() ? tabRect(first).left() : 0;
                m_dragLeft = qBound(minimum, qRound(event->position().x()) - m_dragOffset,
                    qMax(minimum, width() - tabRect(m_pressedIndex).width()));
                const QRectF dragged(m_dragLeft, 0, tabRect(m_pressedIndex).width(), height());
                int target = -1;
                qreal largestOverlap = 0;
                for (int i = first; i < count(); ++i) {
                    if (i == m_pressedIndex) continue;
                    const qreal overlap = dragged.intersected(QRectF(tabRect(i))).width();
                    if (overlap > tabRect(i).width() * 0.5 && overlap > largestOverlap) {
                        target = i;
                        largestOverlap = overlap;
                    }
                }
                if (target >= first) {
                    const int from = m_pressedIndex;
                    QHash<QWidget *, qreal> previousPositions;
                    for (int i = 0; i < count(); ++i)
                        previousPositions.insert(tabButton(i, QTabBar::RightSide), tabRect(i).left() + reorderOffset(i));
                    m_reorderAnimation.stop();
                    m_pressedIndex = target;
                    moveTab(from, target);
                    m_reorderOffsets.clear();
                    for (int i = 0; i < count(); ++i) {
                        auto *button = tabButton(i, QTabBar::RightSide);
                        if (i != target && !tabData(i).toBool())
                            m_reorderOffsets.insert(button, previousPositions.value(button, tabRect(i).left()) - tabRect(i).left());
                    }
                    m_reorderAnimation.setStartValue(1.0);
                    m_reorderAnimation.setEndValue(0.0);
                    m_reorderAnimation.start();
                }
                m_hover = m_pressedIndex;
                updateCloseButtons();
                update();
                event->accept();
                return;
            }
        }
        const int hover = tabAt(event->position().toPoint());
        if (m_hover != hover) { m_hover = hover; updateCloseButtons(); update(); }
        QTabBar::mouseMoveEvent(event);
    }
    void mousePressEvent(QMouseEvent *event) override {
        const int index = tabAt(event->position().toPoint());
        if (event->button() == Qt::RightButton) { event->accept(); return; }
        if (event->button() == Qt::LeftButton && index >= 0 && tabData(index).toBool()) {
            setCurrentIndex(index); event->accept(); return;
        }
        QTabBar::mousePressEvent(event);
        if (event->button() == Qt::LeftButton && index >= 0) {
            m_pressedIndex = index;
            m_pressPosition = event->position().toPoint();
            m_dragOffset = m_pressPosition.x() - tabRect(index).left();
            m_dragLeft = tabRect(index).left();
        }
    }
    void mouseReleaseEvent(QMouseEvent *event) override {
        if (event->button() == Qt::MiddleButton) {
            const int index = tabAt(event->position().toPoint());
            if (index >= 0) {
                if (auto *button = qobject_cast<QAbstractButton *>(tabButton(index, QTabBar::RightSide))) button->click();
            }
            event->accept();
            return;
        }
        finishDrag();
        QTabBar::mouseReleaseEvent(event);
        m_hover = tabAt(event->position().toPoint());
        updateCloseButtons();
        update();
    }
    void contextMenuEvent(QContextMenuEvent *event) override {
        const int index = event->reason() == QContextMenuEvent::Keyboard ? currentIndex() : tabAt(event->pos());
        if (index >= 0 && contextMenuRequested) {
            contextMenuRequested(index, event->globalPos());
            event->accept();
        } else event->ignore();
    }
    void leaveEvent(QEvent *event) override { m_hover = -1; updateCloseButtons(); update(); QTabBar::leaveEvent(event); }
    void focusInEvent(QFocusEvent *event) override { QTabBar::focusInEvent(event); updateCloseButtons(); }
    void focusOutEvent(QFocusEvent *event) override { QTabBar::focusOutEvent(event); updateCloseButtons(); }
    bool event(QEvent *event) override {
        if (event->type() == QEvent::UngrabMouse || event->type() == QEvent::WindowDeactivate || event->type() == QEvent::Hide)
            finishDrag();
        return QTabBar::event(event);
    }
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        if (!m_transparentBackground) painter.fillRect(rect(), browserThemeBackground().color());
        auto paintTab = [&](int index) {
            painter.save();
            const QRectF box = tabBox(index);
            const bool selected = currentIndex() == index;
            painter.setPen(Qt::NoPen);
            const qreal selection = selectionAmount(index);
            painter.setOpacity(0.75 + 0.25 * selection);
            auto *closeButton = tabButton(index, QTabBar::RightSide);
            const QColor pageColor = closeButton ? closeButton->property("pageBackground").value<QColor>() : QColor();
            const QColor activeColor = pageColor.isValid() ? pageColor : browserThemeBackground().color();
            const QColor inactiveColor = activeColor.darker(index == m_hover ? 120 : 150);
            const QColor surface = blend(inactiveColor, activeColor, selection);
            painter.setBrush(surface);
            painter.drawPath(tabShape(index));
            const qreal reveal = closeButton ? closeButton->property("reveal").toReal() : 0;
            if (closeButton) closeButton->move(int(box.right()) - closeButton->width() - 5, qRound(box.center().y() - 11));
            QRectF textBox = box.adjusted(14 - 3 * reveal, 0, -(12 + 22 * reveal), 0);
            const QIcon icon = tabIcon(index);
            if (isTabLoading(index)) {
                painter.setPen(QPen(QColor("#09d7d0"), 2, Qt::SolidLine, Qt::RoundCap));
                painter.setBrush(Qt::NoBrush);
                painter.drawArc(QRectF(textBox.left() + 1, box.center().y() - 7, 14, 14),
                    -int(m_loadingClock.elapsed() % 900) * 360 * 16 / 900, 250 * 16);
                textBox.adjust(24, 0, 0, 0);
            } else if (!icon.isNull()) {
                icon.paint(&painter, QRect(qRound(textBox.left()), qRound(box.center().y() - 8), 16, 16));
                textBox.adjust(24, 0, 0, 0);
            }
            const bool lightSurface = surface.lightnessF() > 0.55;
            painter.setPen(blend(QColor(lightSurface ? "#333333" : "#cccccc"), QColor(lightSurface ? "#005c58" : "#09d7d0"), selection));
            QFont textFont = font(); textFont.setPixelSize(13); textFont.setBold(selected);
            painter.setFont(textFont);
            painter.drawText(textBox, Qt::AlignVCenter | Qt::AlignLeft,
                painter.fontMetrics().elidedText(tabText(index), Qt::ElideRight, int(textBox.width())));
            if (hasFocus() && selected) {
                painter.setPen(QPen(QColor("#09d7d0"), 1));
                painter.setBrush(Qt::NoBrush);
                if (tabData(index).toBool()) painter.drawRect(box.adjusted(2, 2, -2, -3));
                else painter.drawRoundedRect(box.adjusted(2, 2, -2, -3), 6, 6);
            }
            painter.restore();
        };
        const int top = m_dragging ? m_pressedIndex : currentIndex();
        for (int i = 0; i < count(); ++i) if (i != top) paintTab(i);
        if (top >= 0) paintTab(top);
        if (count() > 1 && tabData(0).toBool()) {
            painter.setPen(QPen(QColor("#555555"), 1));
            const int x = tabRect(0).right();
            painter.drawLine(x, 9, x, height() - 9);
        }
        const QRegion surface = surfaceRegion();
        if (surface != m_lastSurface) {
            m_lastSurface = surface;
            if (surfaceChanged) QTimer::singleShot(0, this, [this]() { if (surfaceChanged) surfaceChanged(); });
        }
    }
private:
    void finishDrag() {
        if (m_pressedIndex < 0 && !m_dragging) return;
        const int draggedIndex = m_pressedIndex;
        const bool wasDragging = m_dragging && draggedIndex >= 0 && draggedIndex < count();
        m_pressedIndex = -1;
        m_dragging = false;
        if (wasDragging) {
            QHash<QWidget *, qreal> offsets;
            for (int i = 0; i < count(); ++i)
                offsets.insert(tabButton(i, QTabBar::RightSide), i == draggedIndex ? m_dragLeft - tabRect(i).left() : reorderOffset(i));
            m_reorderAnimation.stop();
            m_reorderOffsets = offsets;
            m_reorderAnimation.setStartValue(1.0);
            m_reorderAnimation.setEndValue(0.0);
            m_reorderAnimation.start();
        }
        if (mouseGrabber() == this) releaseMouse();
        update();
    }
    static QColor blend(const QColor &a, const QColor &b, qreal amount) {
        return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * amount,
            a.greenF() + (b.greenF() - a.greenF()) * amount,
            a.blueF() + (b.blueF() - a.blueF()) * amount);
    }
    qreal selectionAmount(int index) const {
        auto *button = tabButton(index, QTabBar::RightSide);
        return button ? button->property("selection").toReal() : (index == currentIndex() ? 1.0 : 0.0);
    }
    qreal reorderOffset(int index) const {
        return m_reorderOffsets.value(tabButton(index, QTabBar::RightSide), 0) * m_reorderProgress;
    }
    QRectF tabBox(int index) const {
        const bool afterInventory = index == 1 && tabData(0).toBool();
        const bool weaponGap = !tabData(index).toBool() && index + 1 < count();
        QRectF box = QRectF(tabRect(index)).adjusted(afterInventory ? 8 : 0, 3,
            tabData(index).toBool() ? -6 : weaponGap ? -1 : 0, 0);
        box.translate(m_dragging && index == m_pressedIndex ? m_dragLeft - tabRect(index).left() : reorderOffset(index), 0);
        return box;
    }
    QPainterPath tabShape(int index) const {
        const QRectF box = tabBox(index);
        QPainterPath shape;
        constexpr qreal radius = 6;
        constexpr qreal control = radius * 0.5522847498307936;
        if (tabData(index).toBool()) {
            shape.moveTo(box.left(), box.bottom());
            shape.lineTo(box.left(), box.top() + radius);
            shape.cubicTo(box.left(), box.top() + radius - control, box.left() + radius - control, box.top(), box.left() + radius, box.top());
            shape.lineTo(box.right() - radius, box.top());
            shape.cubicTo(box.right() - radius + control, box.top(), box.right(), box.top() + radius - control, box.right(), box.top() + radius);
            shape.lineTo(box.right(), box.bottom());
            shape.closeSubpath();
            return shape;
        }
        // Inactive tabs have square lower corners. Only the selected surface
        // grows outward feet, and is painted last above its neighbours.
        const qreal footRadius = radius * selectionAmount(index);
        const qreal footControl = control * selectionAmount(index);
        const qreal leftBottom = box.left() - footRadius;
        const qreal rightBottom = box.right() + footRadius;
        shape.moveTo(leftBottom, box.bottom());
        shape.cubicTo(leftBottom + footControl, box.bottom(), box.left(), box.bottom() - footRadius + footControl, box.left(), box.bottom() - footRadius);
        shape.lineTo(box.left(), box.top() + radius);
        shape.cubicTo(box.left(), box.top() + radius - control, box.left() + radius - control, box.top(), box.left() + radius, box.top());
        shape.lineTo(box.right() - radius, box.top());
        shape.cubicTo(box.right() - radius + control, box.top(), box.right(), box.top() + radius - control, box.right(), box.top() + radius);
        shape.lineTo(box.right(), box.bottom() - footRadius);
        shape.cubicTo(box.right(), box.bottom() - footRadius + footControl, rightBottom - footControl, box.bottom(), rightBottom, box.bottom());
        shape.closeSubpath();
        return shape;
    }
    QRegion m_lastSurface;
    QHash<QWidget *, qreal> m_reorderOffsets;
    QVariantAnimation m_reorderAnimation;
    qreal m_reorderProgress = 0;
    void updateCloseButtons() {
        for (int i = 0; i < count(); ++i) {
            auto *button = tabButton(i, QTabBar::RightSide);
            if (!button) continue;
            auto *animation = button->findChild<QVariantAnimation *>("tabCloseHoverAnimation");
            const qreal target = button->isEnabled() && (i == m_hover || (hasFocus() && i == currentIndex())) ? 1 : 0;
            if (!animation || (animation->state() == QAbstractAnimation::Running && animation->endValue().toReal() == target)) continue;
            animation->stop();
            animation->setStartValue(button->property("reveal").toReal());
            animation->setEndValue(target);
            animation->start();
        }
    }
    int m_hover = -1;
    bool m_transparentBackground = false;
    int m_pressedIndex = -1;
    int m_dragOffset = 0;
    int m_dragLeft = 0;
    QPoint m_pressPosition;
    bool m_dragging = false;
    QTimer m_loadingTimer;
    QElapsedTimer m_loadingClock;
};
