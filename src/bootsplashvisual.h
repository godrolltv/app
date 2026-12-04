#pragma once

#include <QFontMetricsF>
#include <QIcon>
#include <QPainter>
#include <QPixmap>

// Shared by launcher boot and on-demand Chromium preparation.
inline QPixmap bootSplashVisual() {
    QPixmap image(460, 220);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setPen(QPen(QColor(45, 45, 45, 220), 1));
    painter.setBrush(QColor(26, 26, 26, 204));
    painter.drawRoundedRect(QRectF(0.5, 0.5, image.width() - 1.0, image.height() - 1.0), 9.2, 9.2);
    QFont godrollFont("Space Grotesk");
    godrollFont.setPixelSize(36);
    godrollFont.setWeight(QFont::Bold);
    godrollFont.setLetterSpacing(QFont::AbsoluteSpacing, 2);
    const QFontMetricsF godrollMetrics(godrollFont);
    QFont tvFont("Space Grotesk");
    tvFont.setPixelSize(16);
    tvFont.setWeight(QFont::Bold);
    const QFontMetricsF tvMetrics(tvFont);
    constexpr qreal iconSize = 40, iconSpacing = 12, rowY = 52;
    const qreal godrollWidth = godrollMetrics.horizontalAdvance("GODROLL");
    const qreal rowWidth = iconSize + iconSpacing + godrollWidth + tvMetrics.horizontalAdvance("TV");
    const qreal rowHeight = qMax(iconSize, godrollMetrics.height());
    const qreal rowX = (image.width() - rowWidth) / 2.0;
    const QPixmap logo = QIcon(":/qt/qml/GodrollLauncher/resources/logo.svg").pixmap(iconSize, iconSize);
    painter.drawPixmap(QPointF(rowX, rowY + (rowHeight - iconSize) / 2.0), logo);
    const qreal textX = rowX + iconSize + iconSpacing;
    const qreal textTop = rowY + (rowHeight - godrollMetrics.height()) / 2.0;
    painter.setFont(godrollFont);
    painter.setPen(QColor("#ffffff"));
    painter.drawText(QPointF(textX, textTop + godrollMetrics.ascent()), "GODROLL");
    painter.setFont(tvFont);
    painter.setPen(QColor("#09d7d0"));
    painter.drawText(QPointF(textX + godrollWidth, textTop + 6 + tvMetrics.ascent()), "TV");
    painter.end();
    return image;
}
