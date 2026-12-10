#pragma once

#include <QColor>
#include <QUrl>
#include <QVariant>

inline bool canReadBrowserPageColor(const QUrl &url) {
    return url.scheme() == "https" && url.host() == "godroll.tv" &&
        url.port(443) == 443 && url.userInfo().isEmpty();
}

inline QString browserPageColorScript() {
    return QStringLiteral(R"JS((() => {
        if (location.origin !== 'https://godroll.tv' || !document.body) return null;
        const root = document.documentElement;
        const body = document.body;
        const canvas = document.createElement('canvas');
        canvas.width = canvas.height = 1;
        const ctx = canvas.getContext('2d', {willReadFrequently: true});
        if (!ctx) return null;
        const color = element => {
            ctx.clearRect(0, 0, 1, 1);
            ctx.fillStyle = getComputedStyle(element).backgroundColor;
            ctx.fillRect(0, 0, 1, 1);
            return Array.from(ctx.getImageData(0, 0, 1, 1).data);
        };
        let elements = [body, root];
        // Some layouts leave body/html transparent and paint a full-page shell.
        if (color(body)[3] === 0 && color(root)[3] === 0) {
            const candidates = document.elementsFromPoint(innerWidth / 2, Math.min(8, innerHeight / 2));
            const shell = candidates.find(element => {
                const rect = element.getBoundingClientRect();
                return element !== body && element !== root &&
                    rect.width >= innerWidth * .9 && rect.height >= innerHeight * .5 && color(element)[3] > 0;
            });
            if (shell) {
                elements = [];
                for (let element = shell; element; element = element.parentElement) elements.push(element);
            }
        }
        let rgb = [36, 36, 36], found = false;
        for (const element of elements.reverse()) {
            const rgba = color(element), alpha = rgba[3] / 255;
            if (!alpha) continue;
            found = true;
            rgb = rgb.map((channel, index) => Math.round(rgba[index] * alpha + channel * (1 - alpha)));
        }
        return found ? rgb : null;
    })())JS");
}

inline QColor browserPageColorResult(const QVariant &value) {
    const auto channels = value.toList();
    if (channels.size() != 3) return {};
    for (const auto &channel : channels) {
        bool valid = false;
        const int number = channel.toInt(&valid);
        if (!valid || number < 0 || number > 255) return {};
    }
    return QColor(channels[0].toInt(), channels[1].toInt(), channels[2].toInt());
}

inline QString browserThemeAndPageColorScript() {
    // Only an explicit Godroll theme token is persisted. A loading page,
    // OAuth screen, or route-specific body color is not a new preference.
    return QStringLiteral(R"JS((() => {
        if (location.origin !== 'https://godroll.tv') return null;
        const root = document.documentElement;
        const token = getComputedStyle(root).getPropertyValue('--color-bg-rgb').trim();
        const theme = root.dataset.theme && /^\d{1,3}\s*,\s*\d{1,3}\s*,\s*\d{1,3}$/.test(token)
            ? token.split(',').map(Number) : null;
        return {theme, page: theme || %1};
    })())JS").arg(browserPageColorScript());
}
