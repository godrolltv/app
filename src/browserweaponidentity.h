#pragma once

#include <QUrl>
#include <QStringList>
#include <limits>

inline QString browserWeaponIdentity(const QUrl &url) {
    if (url.scheme() != "https" || url.host() != "godroll.tv" ||
        url.port(443) != 443 || !url.userInfo().isEmpty()) return {};
    auto segments = url.path().split('/', Qt::SkipEmptyParts);
    if (!segments.isEmpty() && segments.first() == "navigate") segments.removeFirst();
    if (segments.isEmpty()) return {};
    const QString hash = segments.first();
    for (const auto character : hash)
        if (character < QLatin1Char('0') || character > QLatin1Char('9')) return {};
    bool valid = false;
    const qulonglong value = hash.toULongLong(&valid);
    if (!valid || value == 0 || value > (std::numeric_limits<quint32>::max)()) return {};
    return QString::number(value);
}
