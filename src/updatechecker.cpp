#include "updatechecker.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QDesktopServices>
#include "launchersettings.h"
#include <QCoreApplication>
#include <QDebug>
#include <QFile>
#include <QDir>
#include <QStandardPaths>
#include <QProcess>
#include <QDateTime>
#include <QFileInfo>
#include <QDirIterator>
#include <QTextStream>
#include <QtConcurrent>
#include <QCryptographicHash>
#include <QHash>
#include <QRegularExpression>
#include <QUuid>
#include <QVersionNumber>

static void logUpdate(const QString &event)
{
    qInfo().noquote() << "Updater:" << event;
#ifndef GODROLL_TEST_SETTINGS
    const auto dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/diagnostics";
    if (!QDir().mkpath(dir)) return;
    QFile file(dir + "/updater.log");
    const auto mode = file.size() > 512 * 1024 ? QIODevice::Truncate : QIODevice::Append;
    if (file.open(QIODevice::WriteOnly | mode))
        file.write((QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs) + " " + event + "\n").toUtf8());
#endif
}

const QString UpdateChecker::UPDATE_API_URL = "https://godroll.tv/app/update";

UpdateChecker::UpdateChecker(QObject *parent, QNetworkAccessManager *networkManager,
                             int checkTimeoutMs, int retryDelayMs, int foregroundIntervalMs)
    : QObject(parent)
    , m_networkManager(networkManager ? networkManager : new QNetworkAccessManager(this))
    , m_checkTimeoutMs(checkTimeoutMs)
    , m_foregroundIntervalMs(foregroundIntervalMs)
    , m_currentVersion(QCoreApplication::applicationVersion())
{
    m_retryTimer.setSingleShot(true);
    m_retryTimer.setTimerType(Qt::PreciseTimer);
    m_retryTimer.setInterval(retryDelayMs);
    connect(&m_retryTimer, &QTimer::timeout, this, &UpdateChecker::startCheck);

    LauncherSettings settings;
    connect(this, &UpdateChecker::downloadFailed, this, [](const QString &message) {
        logUpdate("Update failed: " + message);
    });
    // Check if we just updated from a previous version
    m_updatedToVersion = settings.value("updatedToVersion", "").toString();
    if (!m_updatedToVersion.isEmpty() && m_updatedToVersion == m_currentVersion) {
        // We just updated! Emit signal after a short delay (let QML load first)
        QTimer::singleShot(500, this, [this]() {
            emit justUpdated(m_updatedToVersion);
        });
        // Clear the notification
        settings.remove("updatedToVersion");
    } else {
        // Clear any stale version info
        settings.remove("updatedToVersion");
        m_updatedToVersion.clear();
    }
}

void UpdateChecker::checkForUpdates()
{
    // A manual check supersedes any pending automatic retries.
    m_retryTimer.stop();
    m_retriesLeft = 0;
    startCheck();
}

void UpdateChecker::checkForUpdatesIfNeeded()
{
    if (m_checking || m_downloading || m_retryTimer.isActive()) return;
    // Session-local: the first check after boot is always due, even after a restart.
    const qint64 elapsed = QDateTime::currentMSecsSinceEpoch() - m_lastCheckMs;
    if (m_lastCheckMs && elapsed >= 0 && elapsed < m_foregroundIntervalMs) return;
    m_retriesLeft = 3;
    startCheck();
}

void UpdateChecker::startCheck()
{
    if (m_checking || m_downloading) return;
    m_lastCheckMs = QDateTime::currentMSecsSinceEpoch();
    m_checking = true;
    m_checkError.clear();
    emit checkingChanged();
    
    const QString apiUrl = UPDATE_API_URL;
    QUrl url(apiUrl);
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setRawHeader("Accept", "application/json");
    request.setRawHeader("User-Agent", "GodrollLauncher");
    request.setRawHeader("Cache-Control", "no-cache, no-store");
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    
    qDebug() << "Checking for updates at:" << apiUrl;
    
    QNetworkReply *reply = m_networkManager->get(request);
    m_checkReply = reply;
    QTimer::singleShot(m_checkTimeoutMs, reply, [reply]() {
        if (!reply->isFinished()) {
            reply->setProperty("checkTimedOut", true);
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        onNetworkReply(reply);
    });
}

void UpdateChecker::onNetworkReply(QNetworkReply *reply)
{
    if (reply != m_checkReply) {
        reply->deleteLater();
        return;
    }
    m_checkReply = nullptr;
    
    if (reply->error() != QNetworkReply::NoError) {
        qWarning() << "Update check failed:" << reply->errorString();
        failCheck(checkFailureMessage(reply));
        reply->deleteLater();
        return;
    }
    
    QByteArray responseData = reply->readAll();
    QJsonDocument doc = QJsonDocument::fromJson(responseData);
    
    if (!doc.isObject()) {
        qWarning() << "Invalid JSON response from Godroll.tv update service";
        failCheck("The update service sent an unreadable response. Please try again later.");
        reply->deleteLater();
        return;
    }
    
    QJsonObject release = doc.object();
    static const QRegularExpression versionPattern(QStringLiteral("^v?\\d+\\.\\d+\\.\\d+(?:[-+].+)?$"));
    if (!versionPattern.match(release["tag_name"].toString()).hasMatch()
            || !release["assets"].isArray()) {
        failCheck("The update service sent incomplete information. Please try again later.");
        reply->deleteLater();
        return;
    }
    
    // Get version (tag_name, usually "v1.2.3" format)
    QString tagName = release["tag_name"].toString();
    m_latestVersion = tagName.startsWith("v") ? tagName.mid(1) : tagName;
    
    // Get release notes (body)
    m_releaseNotes = release["body"].toString();
    
    // Get HTML URL (release page)
    m_htmlUrl = release["html_url"].toString();
    
    // Find Windows asset download URL (prefer .zip for auto-update)
    m_downloadUrl = m_htmlUrl; // Default to release page
    m_checksumUrl.clear();
    m_releaseAssetSha256.clear();
    m_downloadSha256.clear();
    QString zipUrl, exeUrl, msiUrl;
    QString zipName, exeName, msiName;
    QString zipDigest, exeDigest, msiDigest;
    QHash<QString, QString> assetUrls;
    QJsonArray assets = release["assets"].toArray();
    for (const QJsonValue &assetVal : assets) {
        QJsonObject asset = assetVal.toObject();
        const QString assetName = asset["name"].toString();
        QString name = assetName.toLower();
        QString url = asset["browser_download_url"].toString();
        assetUrls.insert(name, url);
        QString digest = asset["digest"].toString();
        if (digest.startsWith("sha256:", Qt::CaseInsensitive))
            digest = digest.mid(7).toLower();
        else
            digest.clear();
        // Look for Windows files
        if (name.contains("windows") || name.contains("win")) {
            if (name.endsWith(".zip")) {
                zipUrl = url;
                zipName = assetName;
                zipDigest = digest;
            } else if (name.endsWith(".exe")) {
                exeUrl = url;
                exeName = assetName;
                exeDigest = digest;
            } else if (name.endsWith(".msi")) {
                msiUrl = url;
                msiName = assetName;
                msiDigest = digest;
            }
        } else {
            // Fallback: any zip/exe/msi
            if (name.endsWith(".zip") && zipUrl.isEmpty()) {
                zipUrl = url;
                zipName = assetName;
                zipDigest = digest;
            } else if (name.endsWith(".exe") && exeUrl.isEmpty()) {
                exeUrl = url;
                exeName = assetName;
                exeDigest = digest;
            } else if (name.endsWith(".msi") && msiUrl.isEmpty()) {
                msiUrl = url;
                msiName = assetName;
                msiDigest = digest;
            }
        }
    }
    // Prefer ZIP for auto-update, then exe, then msi
    QString selectedAssetName;
    if (!zipUrl.isEmpty()) {
        m_downloadUrl = zipUrl;
        selectedAssetName = zipName;
        m_releaseAssetSha256 = zipDigest;
    } else if (!exeUrl.isEmpty()) {
        m_downloadUrl = exeUrl;
        selectedAssetName = exeName;
        m_releaseAssetSha256 = exeDigest;
    } else if (!msiUrl.isEmpty()) {
        m_downloadUrl = msiUrl;
        selectedAssetName = msiName;
        m_releaseAssetSha256 = msiDigest;
    }
    if (!selectedAssetName.isEmpty())
        m_checksumUrl = assetUrls.value((selectedAssetName + ".sha256").toLower());
    
    qDebug() << "Download URL:" << m_downloadUrl;
    
    m_updateAvailable = QVersionNumber::fromString(m_latestVersion) > QVersionNumber::fromString(m_currentVersion);
    m_skipped = isVersionSkipped(m_latestVersion);
    logUpdate(QString("current=%1 latest=%2 skipped=%3").arg(m_currentVersion, m_latestVersion).arg(m_skipped));
    
    qDebug() << "Current version:" << m_currentVersion;
    qDebug() << "Latest version:" << m_latestVersion;
    qDebug() << "Update available:" << m_updateAvailable;
    
    emit updateInfoChanged();
    m_retriesLeft = 0;
    m_checking = false;
    emit checkingChanged();
    emit updateCheckComplete(m_updateAvailable);
    
    reply->deleteLater();
}

void UpdateChecker::failCheck(const QString &message)
{
    logUpdate("Check failed: " + message);
    if (m_retriesLeft > 0) {
        --m_retriesLeft;
        m_retryTimer.start();
    }
    m_checkError = message;
    m_checking = false;
    emit checkingChanged();
    emit updateCheckFailed(message);
}

QString UpdateChecker::checkFailureMessage(QNetworkReply *reply)
{
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->property("checkTimedOut").toBool() || reply->error() == QNetworkReply::TimeoutError)
        return "The update check took too long. Please try again.";
    if (status == 429 || (status == 403
            && (reply->rawHeader("X-RateLimit-Remaining") == "0" || reply->hasRawHeader("Retry-After"))))
        return "Too many update checks have been made recently. Please wait a few minutes and try again.";
    if (status == 404)
        return "Update information isn't available right now. Please try again later.";
    if (status == 401 || status == 403)
        return "The update service isn't allowing access right now. Please try again later.";
    if (status >= 500)
        return "The update service is temporarily unavailable. Please try again later.";
    if (reply->error() == QNetworkReply::SslHandshakeFailedError)
        return "A secure connection to the update service couldn't be established. Check your device's date and time, then try again.";
    if (status == 0)
        return "Couldn't connect to the update service. Check your internet connection and try again.";
    return "The update check couldn't be completed. Please try again later.";
}

void UpdateChecker::watchTransfer(QNetworkReply *reply, bool checksum)
{
    auto *timer = new QTimer(reply);
    timer->setSingleShot(true);
    timer->setInterval(checksum ? m_checkTimeoutMs : 2 * m_checkTimeoutMs);
    if (!checksum) {
        // Large files may take minutes. Only time out a stalled connection.
        connect(reply, &QNetworkReply::readyRead, timer, [timer]() { timer->start(); });
    }
    connect(reply, &QNetworkReply::finished, timer, &QTimer::stop);
    connect(timer, &QTimer::timeout, reply, [reply]() {
        if (!reply->isFinished()) {
            reply->setProperty("transferTimedOut", true);
            reply->abort();
        }
    });
    timer->start();
    logUpdate(QString("%1 attempt=%2").arg(checksum ? "checksum" : "download").arg(m_transferRetries + 1));
}

bool UpdateChecker::retryTransfer(QNetworkReply *reply, bool checksum)
{
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const auto error = reply->error();
    const bool timeout = reply->property("transferTimedOut").toBool() || error == QNetworkReply::TimeoutError;
    logUpdate(QString("%1 http=%2 error=%3 timeout=%4")
        .arg(checksum ? "checksum" : "download").arg(status).arg(int(error)).arg(timeout));
    const bool transient = timeout || status == 408 || status >= 500 ||
        error == QNetworkReply::RemoteHostClosedError || error == QNetworkReply::HostNotFoundError ||
        error == QNetworkReply::TemporaryNetworkFailureError || error == QNetworkReply::ConnectionRefusedError;
    if (!transient || m_transferRetries >= 2) return false;
    ++m_transferRetries;
    setStatusText(checksum ? "Retrying verification..." : "Retrying download...");
    QTimer::singleShot(qMin(1000, m_checkTimeoutMs) * m_transferRetries, this,
                       checksum ? &UpdateChecker::requestChecksum : &UpdateChecker::startUpdateDownload);
    return true;
}

void UpdateChecker::openDownloadPage()
{
    if (!m_downloadUrl.isEmpty()) {
        QDesktopServices::openUrl(QUrl(m_downloadUrl));
    } else if (!m_htmlUrl.isEmpty()) {
        QDesktopServices::openUrl(QUrl(m_htmlUrl));
    }
}

void UpdateChecker::skipVersion(const QString &version)
{
    LauncherSettings settings;
    settings.setValue("skippedVersion", version);
    if (m_latestVersion == version && !m_skipped) {
        m_skipped = true;
        emit updateInfoChanged();
    }
    qDebug() << "Skipped version:" << version;
}

bool UpdateChecker::isVersionSkipped(const QString &version)
{
    LauncherSettings settings;
    QString skipped = settings.value("skippedVersion", "").toString();
    return skipped == version;
}

void UpdateChecker::downloadAndInstall()
{
    if (m_checking || m_downloading || m_checksumReply || m_downloadUrl.isEmpty() ||
        (!m_updateAvailable && !canReinstall())) return;
    
    // If URL is not a direct file download, open browser instead
    if (!m_downloadUrl.endsWith(".exe") && !m_downloadUrl.endsWith(".zip") && !m_downloadUrl.endsWith(".msi")) {
        qDebug() << "Download URL is not a direct file, opening browser:" << m_downloadUrl;
        openDownloadPage();
        return;
    }

    if (m_checksumUrl.isEmpty()) {
        setStatusText("Update verification unavailable");
        emit downloadFailed(
            "This update cannot be verified. Please download it manually from the release page.");
        return;
    }
    
    m_downloading = true;
    m_downloadProgress = 0;
    m_transferRetries = 0;
    requestChecksum();
    emit downloadingChanged();
    emit downloadProgressChanged();
}

void UpdateChecker::requestChecksum()
{
    setStatusText("Verifying update...");
    QNetworkRequest checksumRequest{QUrl(m_checksumUrl)};
    checksumRequest.setRawHeader("User-Agent", "GodrollLauncher");
    checksumRequest.setRawHeader("Accept", "text/plain");
    checksumRequest.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                                 QNetworkRequest::NoLessSafeRedirectPolicy);
    checksumRequest.setMaximumRedirectsAllowed(10);
    m_checksumReply = m_networkManager->get(checksumRequest);
    watchTransfer(m_checksumReply, true);
    connect(m_checksumReply, &QNetworkReply::finished,
            this, &UpdateChecker::onChecksumFinished);
}

void UpdateChecker::onChecksumFinished()
{
    if (!m_checksumReply)
        return;

    QNetworkReply *reply = m_checksumReply;
    m_checksumReply = nullptr;
    const QByteArray checksumData = reply->readAll();
    const QNetworkReply::NetworkError networkError = reply->error();
    const QString networkErrorText = reply->errorString();
    reply->deleteLater();

    auto failVerification = [this](const QString &message) {
        m_downloading = false;
        emit downloadingChanged();
        setStatusText("Update verification failed");
        emit downloadFailed(message);
    };

    if (networkError != QNetworkReply::NoError) {
        if (retryTransfer(reply, true)) return;
        qWarning() << "Checksum download failed:" << networkErrorText;
        failVerification("Couldn't verify the update. Check your connection and try again.");
        return;
    }

    const QString checksumText = QString::fromUtf8(checksumData).trimmed();
    const QRegularExpression checksumPattern(
        "^([A-Fa-f0-9]{64})[\\t ]+\\*?([^\\r\\n]+)$");
    const QRegularExpressionMatch match = checksumPattern.match(checksumText);
    const QString expectedFileName = QUrl(m_downloadUrl).fileName();
    if (!match.hasMatch() ||
        QFileInfo(match.captured(2).trimmed()).fileName() != expectedFileName) {
        qWarning() << "Invalid checksum asset for" << expectedFileName;
        failVerification("The update checksum is invalid. Installation was stopped.");
        return;
    }

    const QString checksumSha256 = match.captured(1).toLower();
    if (!m_releaseAssetSha256.isEmpty() &&
        checksumSha256 != m_releaseAssetSha256.toLower()) {
        qWarning() << "Release digest and checksum asset do not match";
        failVerification("The update files don't match. Please check for updates again later.");
        return;
    }

    m_downloadSha256 = checksumSha256;
    m_transferRetries = 0;
    logUpdate("Checksum validated");
    startUpdateDownload();
}

void UpdateChecker::startUpdateDownload()
{
    if (m_downloadSha256.isEmpty()) {
        m_downloading = false;
        emit downloadingChanged();
        setStatusText("Update verification failed");
        emit downloadFailed("The update checksum is missing. Installation was stopped.");
        return;
    }
    
    // Prepare download location
    setStatusText("Downloading...");
    m_downloadProgress = 0;
    emit downloadProgressChanged();
    QString downloadDir = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    QDir dir(downloadDir);
    if (!dir.exists()) {
        dir.mkpath(".");
    }
    
    // Extract filename from URL
    QUrl url(m_downloadUrl);
    QString fileName = url.fileName();
    if (fileName.isEmpty()) {
        fileName = "GodrollLauncher_update.exe";
    }
    
    m_downloadedFilePath = downloadDir + "/" + fileName;
    
    qDebug() << "Downloading update from:" << m_downloadUrl;
    qDebug() << "Saving to:" << m_downloadedFilePath;
    
    // Delete existing file if present
    QFile::remove(m_downloadedFilePath);
    
    // Start download
    QNetworkRequest request(url);
    request.setRawHeader("User-Agent", "GodrollLauncher");
    request.setRawHeader("Accept", "application/octet-stream");
    // GitHub uses redirects for asset downloads - must follow them
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setMaximumRedirectsAllowed(10);
    
    m_downloadReply = m_networkManager->get(request);
    
    // Open file for writing chunks as they arrive
    m_downloadFile = new QFile(m_downloadedFilePath);
    if (!m_downloadFile->open(QIODevice::WriteOnly)) {
        qWarning() << "Failed to open file for writing:" << m_downloadedFilePath;
        m_downloadReply->abort();
        m_downloadReply->deleteLater();
        m_downloadReply = nullptr;
        m_downloading = false;
        emit downloadingChanged();
        emit downloadFailed("Failed to create download file");
        delete m_downloadFile;
        m_downloadFile = nullptr;
        return;
    }
    
    watchTransfer(m_downloadReply, false);
    connect(m_downloadReply, &QNetworkReply::readyRead,
            this, &UpdateChecker::onDownloadReadyRead);
    connect(m_downloadReply, &QNetworkReply::downloadProgress, 
            this, &UpdateChecker::onDownloadProgress);
    connect(m_downloadReply, &QNetworkReply::finished,
            this, &UpdateChecker::onDownloadFinished);
}

void UpdateChecker::onDownloadProgress(qint64 bytesReceived, qint64 bytesTotal)
{
    if (bytesTotal > 0) {
        int progress = static_cast<int>((bytesReceived * 100) / bytesTotal);
        if (progress != m_downloadProgress) {
            m_downloadProgress = progress;
            setStatusText(QString("Downloading %1%").arg(progress));
            emit downloadProgressChanged();
        }
    }
}

void UpdateChecker::onDownloadReadyRead()
{
    if (m_downloadReply && m_downloadFile) {
        m_downloadFile->write(m_downloadReply->readAll());
    }
}

void UpdateChecker::onDownloadFinished()
{
    if (!m_downloadReply) return;
    
    qDebug() << "Download finished, error:" << m_downloadReply->error() 
             << "HTTP status:" << m_downloadReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    
    // Write any remaining data
    if (m_downloadFile) {
        m_downloadFile->write(m_downloadReply->readAll());
        m_downloadFile->close();
        qDebug() << "File size:" << QFileInfo(m_downloadedFilePath).size() << "bytes";
    }
    
    if (m_downloadReply->error() != QNetworkReply::NoError) {
        auto *reply = m_downloadReply;
        m_downloadReply = nullptr;
        reply->deleteLater();
        delete m_downloadFile;
        m_downloadFile = nullptr;
        QFile::remove(m_downloadedFilePath);
        if (retryTransfer(reply, false)) return;
        m_downloading = false;
        emit downloadingChanged();
        setStatusText("Download failed");
        emit downloadFailed("The update could not be downloaded. Check your connection and try again.");
        return;
    }
    
    logUpdate("Download complete; verifying file");
    setStatusText("Checking file...");
    // Check file size
    qint64 fileSize = QFileInfo(m_downloadedFilePath).size();
    if (fileSize == 0) {
        m_downloading = false;
        emit downloadingChanged();
        qWarning() << "Downloaded file is empty";
        setStatusText("Download failed: Empty file");
        emit downloadFailed("Downloaded file is empty");
        m_downloadReply->deleteLater();
        m_downloadReply = nullptr;
        if (m_downloadFile) {
            delete m_downloadFile;
            m_downloadFile = nullptr;
        }
        return;
    }

    if (!m_downloadSha256.isEmpty()) {
        QFile downloadedFile(m_downloadedFilePath);
        if (!downloadedFile.open(QIODevice::ReadOnly)) {
            m_downloading = false;
            emit downloadingChanged();
            setStatusText("Download verification failed");
            emit downloadFailed("The downloaded update could not be verified.");
            m_downloadReply->deleteLater();
            m_downloadReply = nullptr;
            delete m_downloadFile;
            m_downloadFile = nullptr;
            return;
        }

        QCryptographicHash hasher(QCryptographicHash::Sha256);
        if (!hasher.addData(&downloadedFile) ||
            QString::fromLatin1(hasher.result().toHex()).toLower() != m_downloadSha256) {
            downloadedFile.close();
            QFile::remove(m_downloadedFilePath);
            m_downloading = false;
            emit downloadingChanged();
            setStatusText("Download verification failed");
            emit downloadFailed("The downloaded update did not pass its integrity check.");
            m_downloadReply->deleteLater();
            m_downloadReply = nullptr;
            delete m_downloadFile;
            m_downloadFile = nullptr;
            return;
        }
    }
    
    qDebug() << "Download complete:" << m_downloadedFilePath << "(" << fileSize << "bytes)";
    
    // Clean up file handle
    if (m_downloadFile) {
        delete m_downloadFile;
        m_downloadFile = nullptr;
    }
    
    logUpdate("Verified update package");
    emit downloadComplete(m_downloadedFilePath);
    
    // Check if it's a ZIP file
    if (m_downloadedFilePath.endsWith(".zip", Qt::CaseInsensitive)) {
        setStatusText("Installing...");
        m_downloadProgress = 100;
        emit downloadProgressChanged();
        
        // Small delay before starting installation to show "Installing..." message
        QTimer::singleShot(150, this, [this]() {
            setStatusText("Extracting files...");
            // Extract asynchronously to avoid UI freeze
            startAsyncExtraction(m_downloadedFilePath);
        });
    } else {
        m_downloading = false;
        emit downloadingChanged();
        // Launch the installer and quit
        launchInstallerAndQuit(m_downloadedFilePath);
    }
    
    m_downloadReply->deleteLater();
    m_downloadReply = nullptr;
}

void UpdateChecker::launchInstallerAndQuit(const QString &installerPath)
{
    qDebug() << "Launching installer:" << installerPath;
    
    // Start the installer as a detached process
    bool started = QProcess::startDetached(installerPath, QStringList());
    
    if (started) {
        qDebug() << "Installer started, quitting application...";
        // Quit the application to allow the installer to run
        QCoreApplication::quit();
    } else {
        qWarning() << "Failed to start installer";
        // Open the folder containing the downloaded file
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(installerPath).absolutePath()));
        emit downloadFailed("Failed to start installer. File saved to: " + installerPath);
    }
}

void UpdateChecker::clearUpdateNotification()
{
    LauncherSettings settings;
    settings.remove("updatedToVersion");
    m_updatedToVersion.clear();
    emit updatedToVersionChanged();
}

void UpdateChecker::setStatusText(const QString &text)
{
    if (m_statusText != text) {
        m_statusText = text;
        emit statusTextChanged();
    }
}

void UpdateChecker::startAsyncExtraction(const QString &zipPath)
{
    // Store app paths before starting the thread (must be called from main thread)
    QString appDir = QCoreApplication::applicationDirPath();
    QString appExe = QCoreApplication::applicationFilePath();
    qint64 launcherPid = QCoreApplication::applicationPid();
    
    // Create watcher if needed
    if (!m_extractionWatcher) {
        m_extractionWatcher = new QFutureWatcher<bool>(this);
        connect(m_extractionWatcher, &QFutureWatcher<bool>::finished,
                this, &UpdateChecker::onExtractionFinished);
    }
    
    // Run extraction in a separate thread
    QFuture<bool> future = QtConcurrent::run([zipPath, appDir, appExe, launcherPid]() {
        return extractZipAndReplace(zipPath, appDir, appExe, launcherPid);
    });
    
    m_extractionWatcher->setFuture(future);
}

void UpdateChecker::onExtractionFinished()
{
    bool success = m_extractionWatcher->result();
    
    if (success) {
        // The external updater is now the sole owner of replacement and restart.
        // It waits for this exact PID to exit before touching application files.
        LauncherSettings settings;
        settings.setValue("updatedToVersion", m_latestVersion);
        setStatusText("Restarting...");
        QCoreApplication::quit();
    } else {
        m_downloading = false;
        emit downloadingChanged();
        emit downloadFailed("Failed to extract update. Please download manually.");
    }
}

bool UpdateChecker::extractZipAndReplace(const QString &zipPath, const QString &appDir,
                                         const QString &appExe, qint64 launcherPid)
{
    qDebug() << "Extracting ZIP:" << zipPath;

    const QString updateId = QUuid::createUuid().toString(QUuid::Id128);
    const QString tempRoot = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    const QString tempExtractDir = tempRoot + "/GodrollUpdate-" + updateId;
    
    // Clean up any previous temp extraction
    QDir tempDir(tempExtractDir);
    if (tempDir.exists()) {
        tempDir.removeRecursively();
    }
    tempDir.mkpath(".");
    
    // Use PowerShell to extract ZIP (Windows built-in)
    QProcess extractProcess;
    QString zipPathEscaped = QString(zipPath).replace("'", "''");
    QString tempExtractDirEscaped = QString(tempExtractDir).replace("'", "''");
    QString psCommand = QString(
        "Expand-Archive -Path '%1' -DestinationPath '%2' -Force"
    ).arg(zipPathEscaped, tempExtractDirEscaped);
    
    qDebug() << "Running PowerShell:" << psCommand;
    
    extractProcess.start("powershell.exe", QStringList() << "-NoProfile" << "-NonInteractive"
                                                        << "-Command" << psCommand);
    if (!extractProcess.waitForStarted(10000) ||
        !extractProcess.waitForFinished(60000) ||
        extractProcess.exitStatus() != QProcess::NormalExit ||
        extractProcess.exitCode() != 0) {
        qWarning() << "Failed to extract ZIP:" << extractProcess.readAllStandardError();
        return false;
    }
    
    qDebug() << "ZIP extracted to:" << tempExtractDir;
    
    // Locate the deploy root by finding the executable in the extracted tree.
    QString sourceExe;
    QDirIterator exeIterator(tempExtractDir, {QFileInfo(appExe).fileName()},
                             QDir::Files, QDirIterator::Subdirectories);
    if (exeIterator.hasNext())
        sourceExe = exeIterator.next();
    if (sourceExe.isEmpty()) {
        qWarning() << "The update archive does not contain" << QFileInfo(appExe).fileName();
        return false;
    }
    const QString sourceDir = QFileInfo(sourceExe).absolutePath();
    qDebug() << "Source directory for update:" << sourceDir;

    auto psQuote = [](QString value) {
        return value.replace("'", "''");
    };

    const QString updaterPath = tempRoot + "/godroll-update-" + updateId + ".ps1";
    const QString failureLog = tempRoot + "/godroll-update-" + updateId + ".log";
    const QString backupDir = tempRoot + "/GodrollBackup-" + updateId;
    QFile updaterFile(updaterPath);
    if (!updaterFile.open(QIODevice::WriteOnly | QIODevice::Text)) {
        qWarning() << "Failed to create update helper:" << updaterPath;
        return false;
    }

    QTextStream stream(&updaterFile);
    stream << "$ErrorActionPreference = 'Stop'\r\n";
    stream << QString("$launcherPid = %1\r\n").arg(launcherPid);
    stream << QString("$sourceDir = '%1'\r\n").arg(psQuote(QDir::toNativeSeparators(sourceDir)));
    stream << QString("$sourceExe = '%1'\r\n").arg(psQuote(QDir::toNativeSeparators(sourceExe)));
    stream << QString("$appDir = '%1'\r\n").arg(psQuote(QDir::toNativeSeparators(appDir)));
    stream << QString("$appExe = '%1'\r\n").arg(psQuote(QDir::toNativeSeparators(appExe)));
    stream << QString("$stagingDir = '%1'\r\n").arg(psQuote(QDir::toNativeSeparators(tempExtractDir)));
    stream << QString("$zipPath = '%1'\r\n").arg(psQuote(QDir::toNativeSeparators(zipPath)));
    stream << QString("$failureLog = '%1'\r\n").arg(psQuote(QDir::toNativeSeparators(failureLog)));
    stream << QString("$backupDir = '%1'\r\n").arg(psQuote(QDir::toNativeSeparators(backupDir)));
    stream << QString("$updaterPath = '%1'\r\n").arg(psQuote(QDir::toNativeSeparators(updaterPath)));
    stream << "$newFiles = [System.Collections.Generic.List[string]]::new()\r\n";
    stream << "try {\r\n";
    stream << "  $launcher = Get-Process -Id $launcherPid -ErrorAction SilentlyContinue\r\n";
    stream << "  if ($null -ne $launcher) { Wait-Process -Id $launcherPid -Timeout 60 -ErrorAction Stop }\r\n";
    stream << "  New-Item -ItemType Directory -Path $backupDir -Force | Out-Null\r\n";
    stream << "  Get-ChildItem -LiteralPath $sourceDir -Recurse -File | ForEach-Object {\r\n";
    stream << "    $relativePath = $_.FullName.Substring($sourceDir.Length).TrimStart('\\')\r\n";
    stream << "    $targetPath = Join-Path $appDir $relativePath\r\n";
    stream << "    if (Test-Path -LiteralPath $targetPath) {\r\n";
    stream << "      $backupPath = Join-Path $backupDir $relativePath\r\n";
    stream << "      New-Item -ItemType Directory -Path (Split-Path $backupPath) -Force | Out-Null\r\n";
    stream << "      Copy-Item -LiteralPath $targetPath -Destination $backupPath -Force -ErrorAction Stop\r\n";
    stream << "    } else { [void]$newFiles.Add($targetPath) }\r\n";
    stream << "  }\r\n";
    stream << "  Copy-Item -Path (Join-Path $sourceDir '*') -Destination $appDir -Recurse -Force -ErrorAction Stop\r\n";
    stream << "  if (-not (Test-Path -LiteralPath $appExe)) { throw 'Updated executable is missing.' }\r\n";
    stream << "  $sourceHash = (Get-FileHash -LiteralPath $sourceExe -Algorithm SHA256).Hash\r\n";
    stream << "  $installedHash = (Get-FileHash -LiteralPath $appExe -Algorithm SHA256).Hash\r\n";
    stream << "  if ($sourceHash -ne $installedHash) { throw 'Updated executable verification failed.' }\r\n";
    stream << "  Remove-Item -LiteralPath $backupDir -Recurse -Force -ErrorAction SilentlyContinue\r\n";
    stream << "  Remove-Item -LiteralPath $stagingDir -Recurse -Force -ErrorAction SilentlyContinue\r\n";
    stream << "  Remove-Item -LiteralPath $zipPath -Force -ErrorAction SilentlyContinue\r\n";
    stream << "  Start-Process -FilePath $appExe -WorkingDirectory $appDir\r\n";
    stream << "} catch {\r\n";
    stream << "  Set-Content -LiteralPath $failureLog -Value $_.Exception.ToString()\r\n";
    stream << "  foreach ($newFile in $newFiles) { Remove-Item -LiteralPath $newFile -Force -ErrorAction SilentlyContinue }\r\n";
    stream << "  if (Test-Path -LiteralPath $backupDir) { Copy-Item -Path (Join-Path $backupDir '*') -Destination $appDir -Recurse -Force -ErrorAction SilentlyContinue }\r\n";
    stream << "  Remove-Item -LiteralPath $backupDir -Recurse -Force -ErrorAction SilentlyContinue\r\n";
    stream << "  if (Test-Path -LiteralPath $appExe) { Start-Process -FilePath $appExe -WorkingDirectory $appDir -ArgumentList '--update-failed' }\r\n";
    stream << "}\r\n";
    stream << "Start-Sleep -Milliseconds 500\r\n";
    stream << "Remove-Item -LiteralPath $updaterPath -Force -ErrorAction SilentlyContinue\r\n";
    updaterFile.close();

    qDebug() << "Created update helper:" << updaterPath;
    const bool started = QProcess::startDetached(
        "powershell.exe",
        {"-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass",
         "-WindowStyle", "Hidden", "-File", QDir::toNativeSeparators(updaterPath)});
    if (!started)
        qWarning() << "Failed to start update helper";
    return started;
}
