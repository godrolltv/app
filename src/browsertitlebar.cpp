#include "browsertitlebar.h"

#include <QAbstractButton>
#include <QApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QVariantAnimation>
#include <QWindow>
#include <QFocusEvent>
#include <QStyle>
#include <QSignalBlocker>

namespace {
const QColor Surface("#1a1a1a");
const QColor Foreground("#eeeeee");
const QColor Accent("#09d7d0");
const QColor Hover("#303030");

class WindowButton final : public QAbstractButton {
public:
    enum Action { Minimize, Maximize, Close };
    WindowButton(Action action, bool mac, QWidget *parent)
        : QAbstractButton(parent), m_action(action), m_mac(mac) {
        setFixedSize(mac ? 28 : 44, 28);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::ArrowCursor);
        setObjectName(action == Close ? "browserClose" : action == Minimize ? "browserMinimize" : "browserMaximize");
        refresh();
        m_hover.setObjectName("browserButtonHoverAnimation");
        m_hover.setParent(this);
        m_hover.setDuration(140);
        m_hover.setEasingCurve(QEasingCurve::OutCubic);
        connect(&m_hover, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
            m_amount = value.toReal(); update();
        });
    }
    void setRestored(bool restored) { m_restored = restored; refresh(); update(); }

protected:
    void enterEvent(QEnterEvent *event) override { animate(1); QAbstractButton::enterEvent(event); }
    void leaveEvent(QEvent *event) override { animate(0); QAbstractButton::leaveEvent(event); }
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF box = QRectF(rect()).adjusted(2, 2, -2, -2);
        if (property("floatingClose").toBool()) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(Surface);
            painter.drawRoundedRect(box, 6, 6);
        }
        QColor fill = m_action == Close && !m_mac ? QColor("#b83542") : Hover;
        fill.setAlphaF(isDown() ? 1 : m_amount);
        painter.setPen(Qt::NoPen);
        painter.setBrush(fill);
        painter.drawRoundedRect(box, 6, 6);
        if (hasFocus() && m_keyboardFocus) {
            painter.setPen(QPen(Accent, 2)); painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(box.adjusted(1, 1, -1, -1), 5, 5);
        }
        painter.translate(width() / 2.0, height() / 2.0);
        const qreal scale = 1 + (m_mac ? 0.04 : 0.08) * m_amount;
        painter.scale(scale, scale);
        if (m_mac) {
            const QColor color = m_action == Close ? QColor("#ff5f57")
                               : m_action == Minimize ? QColor("#febc2e") : QColor("#28c840");
            painter.setPen(Qt::NoPen); painter.setBrush(color);
            painter.drawEllipse(QRectF(-6, -6, 12, 12));
            painter.setOpacity(hasFocus() && m_keyboardFocus ? 1 : m_amount);
            painter.setPen(QPen(QColor("#202020"), 1.2));
        } else painter.setPen(QPen(Foreground, 1.5));
        painter.setBrush(Qt::NoBrush);
        const qreal d = m_mac ? 3 : 5;
        if (m_action == Close) {
            painter.drawLine(QPointF(-d, -d), QPointF(d, d));
            painter.drawLine(QPointF(-d, d), QPointF(d, -d));
        } else if (m_action == Minimize) {
            painter.drawLine(QPointF(-d, 0), QPointF(d, 0));
        } else if (m_restored && !m_mac) {
            painter.drawRect(QRectF(-3, -5, 8, 8));
            painter.setBrush(Surface);
            painter.drawRect(QRectF(-5, -3, 8, 8));
        } else {
            painter.drawRect(QRectF(-d, -d, d * 2, d * 2));
        }
    }

    void focusInEvent(QFocusEvent *event) override {
        m_keyboardFocus = event->reason() == Qt::TabFocusReason || event->reason() == Qt::BacktabFocusReason ||
                          event->reason() == Qt::ShortcutFocusReason;
        QAbstractButton::focusInEvent(event); update();
    }
    void focusOutEvent(QFocusEvent *event) override {
        m_keyboardFocus = false; QAbstractButton::focusOutEvent(event); update();
    }

private:
    void refresh() {
        const QString label = m_action == Close ? "Close" : m_action == Minimize ? "Minimize"
                              : m_restored ? "Restore" : "Maximize";
        setAccessibleName(label); setToolTip(label);
    }
    void animate(qreal end) {
        if (!style()->styleHint(QStyle::SH_Widget_Animate, nullptr, this)) {
            m_hover.stop(); m_amount = end; update(); return;
        }
        m_hover.stop();
        {
            const QSignalBlocker blocker(&m_hover);
            m_hover.setStartValue(m_amount);
            m_hover.setEndValue(end);
        }
        m_hover.start();
    }
    Action m_action;
    bool m_mac;
    bool m_restored = false;
    bool m_keyboardFocus = false;
    qreal m_amount = 0;
    QVariantAnimation m_hover;
};
}

QWidget *createBrowserCloseButton(QWidget *owner) {
    auto *button = new WindowButton(WindowButton::Close, false, owner);
    button->setObjectName("browserHeaderlessClose");
    button->setProperty("floatingClose", true);
    button->setFixedSize(36, 32);
    QObject::connect(button, &QAbstractButton::clicked, owner, [owner]() { owner->close(); });
    return button;
}

QAbstractButton *createBrowserCloseAllButton(QWidget *parent) {
    auto *button = new WindowButton(WindowButton::Close, false, parent);
    button->setObjectName("browserCloseAllTabs");
    button->setProperty("floatingClose", true);
    button->setFixedSize(28, 28);
    button->setAccessibleName("Close all tabs");
    // Qt's tooltip placement keeps the popup inside the current screen.
    button->setToolTip("Close all tabs");
    return button;
}

BrowserTitleBar::ControlPlacement BrowserTitleBar::platformPlacement() {
#ifdef Q_OS_MACOS
    return ControlPlacement::MacLeft;
#else
    return ControlPlacement::WindowsRight;
#endif
}

BrowserTitleBar::BrowserTitleBar(QWidget *window, ControlPlacement placement)
    : QWidget(window), m_owner(window), m_brand(new QWidget(this)),
      m_controls(new QWidget(this)), m_placement(placement) {
    setObjectName("browserTitleBar");
    setFixedHeight(32);
    setAutoFillBackground(true);
    QPalette colors = palette(); colors.setColor(QPalette::Window, Surface); setPalette(colors);
    m_brand->setObjectName("browserBrand");
    m_brand->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto *brandLayout = new QHBoxLayout(m_brand);
    brandLayout->setContentsMargins(0, 0, 0, 0);
    brandLayout->setSpacing(8);
    auto *logo = new QLabel(m_brand);
    logo->setFixedSize(20, 20);
    const auto dpr = devicePixelRatioF();
    auto pixmap = QIcon(":/qt/qml/GodrollLauncher/resources/logo.svg").pixmap(QSize(20, 20) * dpr);
    pixmap.setDevicePixelRatio(dpr);
    logo->setPixmap(pixmap);
    auto *name = new QLabel("Godroll.tv", m_brand);
    name->setObjectName("browserBrandText");
    QFont brandFont("Space Grotesk"); brandFont.setPixelSize(14); brandFont.setWeight(QFont::Bold);
    name->setTextFormat(Qt::PlainText);
    name->setFont(brandFont);
    name->setStyleSheet("color: #eeeeee; background: transparent;");
    brandLayout->addWidget(logo); brandLayout->addWidget(name);
    m_brand->adjustSize();
    auto *buttons = new QHBoxLayout(m_controls);
    buttons->setContentsMargins(0, 0, 0, 0); buttons->setSpacing(0);
    const bool mac = placement == ControlPlacement::MacLeft;
    // Construct in visual order as well: Qt may rebuild child focus chains
    // while the title bar is inserted into its final window layout.
    auto *first = new WindowButton(mac ? WindowButton::Close : WindowButton::Minimize, mac, m_controls);
    auto *second = new WindowButton(mac ? WindowButton::Minimize : WindowButton::Maximize, mac, m_controls);
    auto *third = new WindowButton(mac ? WindowButton::Maximize : WindowButton::Close, mac, m_controls);
    auto *close = mac ? first : third;
    auto *minimize = mac ? second : first;
    auto *maximize = mac ? third : second;
    m_maximize = maximize;
    if (mac) {
        buttons->addWidget(close); buttons->addWidget(minimize); buttons->addWidget(maximize);
        QWidget::setTabOrder(close, minimize); QWidget::setTabOrder(minimize, maximize);
    } else {
        buttons->addWidget(minimize); buttons->addWidget(maximize); buttons->addWidget(close);
        QWidget::setTabOrder(minimize, maximize); QWidget::setTabOrder(maximize, close);
    }
    m_controls->adjustSize();
    connect(minimize, &QAbstractButton::clicked, window, &QWidget::showMinimized);
    connect(maximize, &QAbstractButton::clicked, this, &BrowserTitleBar::toggleMaximized);
    connect(close, &QAbstractButton::clicked, this, [this]() {
        if (m_closeHandler) m_closeHandler();
        else m_owner->close();
    });
    window->installEventFilter(this);
}

void BrowserTitleBar::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    m_controls->move(m_placement == ControlPlacement::MacLeft ? 4 : width() - m_controls->width() - 4,
                     (height() - m_controls->height()) / 2);
    updateBrand();
}

void BrowserTitleBar::setPageTitle(const QString &title) {
    m_title = title.trimmed().isEmpty() ? QStringLiteral("Godroll.tv") : title.trimmed();
    updateBrand();
}

void BrowserTitleBar::setCloseButtonVisible(bool visible) {
    m_controls->findChild<QWidget *>("browserClose")->setVisible(visible);
    m_controls->adjustSize();
    updateBrand();
}

void BrowserTitleBar::setCloseHandler(std::function<void()> handler, const QString &label) {
    m_closeHandler = std::move(handler);
    auto *close = m_controls->findChild<QWidget *>("browserClose");
    close->setToolTip(label);
    close->setAccessibleName(label);
}

void BrowserTitleBar::updateBrand() {
    auto *label = m_brand->findChild<QLabel *>("browserBrandText");
    const int available = qMax(0, width() - 2 * (m_controls->width() + 16) - 28);
    label->setText(label->fontMetrics().elidedText(m_title, Qt::ElideRight, available));
    label->setAccessibleName(m_title);
    label->setToolTip(m_title);
    m_brand->adjustSize();
    m_brand->move((width() - m_brand->width()) / 2, (height() - m_brand->height()) / 2);
}

void BrowserTitleBar::toggleMaximized() {
    if (m_maximizeHandler) { m_maximizeHandler(); return; }
    if (m_owner->isMaximized()) m_owner->showNormal(); else m_owner->showMaximized();
}

void BrowserTitleBar::setMaximizeHandler(std::function<void()> handler) {
    m_maximizeHandler = std::move(handler);
}

void BrowserTitleBar::setBeforeMoveHandler(std::function<void()> handler) {
    m_beforeMoveHandler = std::move(handler);
}

void BrowserTitleBar::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        m_dragOrigin = event->globalPosition();
        m_dragCandidate = true;
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void BrowserTitleBar::mouseMoveEvent(QMouseEvent *event) {
    if (!(event->buttons() & Qt::LeftButton)) m_dragCandidate = false;
    if (m_dragCandidate && (event->globalPosition() - m_dragOrigin).manhattanLength() >= QApplication::startDragDistance()) {
        m_dragCandidate = false;
        if (m_beforeMoveHandler) m_beforeMoveHandler();
        if (m_owner->isVisible() && m_owner->windowHandle())
            m_owner->windowHandle()->startSystemMove();
    }
    event->accept();
}

void BrowserTitleBar::mouseReleaseEvent(QMouseEvent *event) {
    m_dragCandidate = false;
    if (event->button() == Qt::LeftButton) { event->accept(); return; }
    QWidget::mouseReleaseEvent(event);
}

void BrowserTitleBar::mouseDoubleClickEvent(QMouseEvent *event) {
    m_dragCandidate = false;
    if (event->button() == Qt::LeftButton) { toggleMaximized(); event->accept(); return; }
    QWidget::mouseDoubleClickEvent(event);
}

bool BrowserTitleBar::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_owner && (event->type() == QEvent::WindowStateChange ||
                              event->type() == QEvent::DynamicPropertyChange)) {
        const auto target = m_owner->property("browserMaximizeTarget");
        static_cast<WindowButton *>(m_maximize)->setRestored(target.isValid() ? target.toBool() :
            (m_owner->isMaximized() || m_owner->property("browserMarginMaximized").toBool()));
    }
    return QWidget::eventFilter(watched, event);
}
