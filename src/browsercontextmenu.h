#pragma once

#include <QAction>
#include <QDebug>
#include <QMenu>
#include <QUrl>
#include <QFile>
#include <QBuffer>
#include <QImageReader>
#include <QWebEnginePage>
#include <functional>

inline bool browserContextUrlAllowed(const QUrl &url) {
    return url.isValid() && (url.scheme() == "https" || url.scheme() == "http") &&
           !url.host().isEmpty() && url.userInfo().isEmpty();
}

inline QIcon browserMenuIcon(const QString &name) {
    QFile file(":/qt/qml/GodrollLauncher/resources/lucide/" + name + ".svg");
    if (!file.open(QIODevice::ReadOnly)) return {};
    const auto source = file.readAll();
    QIcon icon;
    for (const auto mode : {QIcon::Normal, QIcon::Active, QIcon::Selected, QIcon::Disabled}) {
        QByteArray svg = source;
        if (name == QStringLiteral("square"))
            svg.replace("fill=\"none\"", "fill=\"currentColor\"");
        svg.replace("currentColor", mode == QIcon::Disabled ? "#888888" :
                    (mode == QIcon::Selected || mode == QIcon::Active) ? "#1a1a1a" : "#eeeeee");
        QBuffer buffer(&svg);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer, "svg");
        reader.setScaledSize(QSize(48, 48));
        auto pixmap = QPixmap::fromImage(reader.read());
        pixmap.setDevicePixelRatio(2);
        icon.addPixmap(pixmap, mode);
    }
    return icon;
}

inline void prepareBrowserMenuActions(QMenu *menu, QWebEnginePage *page) {
    for (auto *action : menu->actions()) {
        if (action == page->action(QWebEnginePage::SavePage) ||
            action == page->action(QWebEnginePage::ViewSource) ||
            action == page->action(QWebEnginePage::DownloadLinkToDisk))
            menu->removeAction(action);
        else if (action->menu()) prepareBrowserMenuActions(action->menu(), page);
    }
    const std::pair<QWebEnginePage::WebAction, const char *> icons[] = {
        {QWebEnginePage::Back, "arrow-left"}, {QWebEnginePage::Forward, "arrow-right"},
        {QWebEnginePage::Reload, "rotate-cw"}, {QWebEnginePage::Stop, "square"},
        {QWebEnginePage::Cut, "scissors"}, {QWebEnginePage::Copy, "copy"},
        {QWebEnginePage::Paste, "clipboard-paste"}, {QWebEnginePage::PasteAndMatchStyle, "clipboard-paste"},
        {QWebEnginePage::Undo, "undo-2"}, {QWebEnginePage::Redo, "redo-2"},
        {QWebEnginePage::SelectAll, "square-dashed"},
        {QWebEnginePage::OpenLinkInThisWindow, "external-link"},
        {QWebEnginePage::OpenLinkInNewWindow, "external-link"},
        {QWebEnginePage::OpenLinkInNewTab, "external-link"},
        {QWebEnginePage::OpenLinkInNewBackgroundTab, "external-link"},
        {QWebEnginePage::CopyLinkToClipboard, "link"},
        {QWebEnginePage::CopyImageToClipboard, "copy"}, {QWebEnginePage::CopyImageUrlToClipboard, "link"},
        {QWebEnginePage::CopyMediaUrlToClipboard, "link"},
        {QWebEnginePage::DownloadLinkToDisk, "download"}, {QWebEnginePage::DownloadImageToDisk, "download"},
        {QWebEnginePage::DownloadMediaToDisk, "download"},
        {QWebEnginePage::ToggleMediaPlayPause, "play"}, {QWebEnginePage::ToggleMediaMute, "volume-2"},
        {QWebEnginePage::ToggleMediaLoop, "repeat"}, {QWebEnginePage::ToggleMediaControls, "settings-2"},
        {QWebEnginePage::InspectElement, "code"}, {QWebEnginePage::ExitFullScreen, "maximize"}
    };
    for (const auto &[type, name] : icons) {
        auto *action = page->action(type);
        action->setIcon(browserMenuIcon(QString::fromLatin1(name)));
        action->setIconVisibleInMenu(true);
    }
    auto *stop = page->action(QWebEnginePage::Stop);
    auto *reload = page->action(QWebEnginePage::Reload);
    if (menu->actions().contains(stop) && menu->actions().contains(reload)) {
        menu->removeAction(stop);
        menu->insertAction(reload, stop);
    }
    menu->setSeparatorsCollapsible(true);
}

inline void configureBrowserContextMenu(QMenu *menu,
                                       std::function<QUrl()> currentUrl,
                                       std::function<bool(const QUrl &)> openExternal,
                                       QWebEnginePage *page = nullptr) {
    if (page) prepareBrowserMenuActions(menu, page);
    menu->setObjectName("godrollBrowserContextMenu");
    menu->setWindowFlag(Qt::FramelessWindowHint, true);
    menu->setAttribute(Qt::WA_TranslucentBackground);
    menu->setStyleSheet(QStringLiteral(R"CSS(
        QMenu {
            background: #1a1a1a;
            color: #eeeeee;
            border: 1px solid #353535;
            border-radius: 8px;
            padding: 6px;
            font-family: "Space Grotesk";
            font-size: 13px;
        }
        QMenu::item { padding: 8px 28px 8px 14px; border-radius: 4px; }
        QMenu::item:selected { background: #09d7d0; color: #1a1a1a; }
        QMenu::item:disabled { color: #888888; }
        QMenu::separator { height: 1px; background: #353535; margin: 5px 8px; }
        QMenu::icon { left: 6px; }
    )CSS"));
    if (!menu->actions().isEmpty()) menu->addSeparator();
    auto *action = menu->addAction(QStringLiteral("Open in Default Browser"));
    action->setObjectName("openPageInDefaultBrowser");
    action->setIcon(browserMenuIcon("external-link"));
    action->setIconVisibleInMenu(true);
    action->setEnabled(browserContextUrlAllowed(currentUrl()));
    QObject::connect(action, &QAction::triggered, menu,
                     [currentUrl = std::move(currentUrl), openExternal = std::move(openExternal)]() {
        const auto url = currentUrl();
        if (browserContextUrlAllowed(url) && !openExternal(url))
            qWarning() << "Godroll.tv couldn't open this page in your default browser.";
    });
}
