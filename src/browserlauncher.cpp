#include "browserlauncher.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>

bool tryOpenBrowserAppWindow(const QUrl &url)
{
#ifdef Q_OS_WIN
    QSettings defaultBrowser(
        "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\https\\UserChoice",
        QSettings::NativeFormat);
    if (!defaultBrowser.value("ProgId").toString().startsWith("ChromeHTML", Qt::CaseInsensitive))
        return false;

    const QStringList paths {
        QStandardPaths::findExecutable("chrome"),
        "C:/Program Files/Google/Chrome/Application/chrome.exe",
        "C:/Program Files (x86)/Google/Chrome/Application/chrome.exe",
        QDir::homePath() + "/AppData/Local/Google/Chrome/Application/chrome.exe"
    };
    for (const QString &path : paths) {
        if (!path.isEmpty() && QFileInfo(path).isFile() &&
            QProcess::startDetached(path, {"--app=" + url.toString(QUrl::FullyEncoded)}))
            return true;
    }
#else
    Q_UNUSED(url)
#endif
    return false;
}
