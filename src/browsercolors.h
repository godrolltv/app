#pragma once

#include "launchersettings.h"
#include <QColor>

class BrowserThemeBackground {
public:
    BrowserThemeBackground() : m_color(LauncherSettings().value("browser/lastThemeBackground").toString()) {}
    QColor color() const { return m_color.isValid() ? m_color : QColor("#141414"); }
    bool remember(const QColor &color) {
        if (!color.isValid() || color.alpha() != 255 || color == m_color) return false;
        m_color = color;
        LauncherSettings().setValue("browser/lastThemeBackground", color.name());
        return true;
    }
private:
    QColor m_color;
};

inline BrowserThemeBackground &browserThemeBackground() {
    static BrowserThemeBackground theme;
    return theme;
}
