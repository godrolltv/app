#include <QtTest>
#include <QQueue>
#include <QTemporaryDir>
#include <QUuid>
#include "launchersettings.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <cstring>
#include "weaponloader.h"
#include "weaponsearchmodel.h"
#include "updatechecker.h"

struct Response {
    QByteArray body;
    int status = 200;
    QNetworkReply::NetworkError error = QNetworkReply::NoError;
    int delay = 0; // -1 simulates a connection that never finishes.
    QList<QPair<QByteArray, QByteArray>> headers;
};

class FakeReply : public QNetworkReply {
public:
    FakeReply(const QNetworkRequest &request, const Response &response, QObject *parent)
        : QNetworkReply(parent), m_response(response) {
        setRequest(request);
        setUrl(request.url());
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, response.status);
        for (const auto &header : response.headers)
            setRawHeader(header.first, header.second);
        open(QIODevice::ReadOnly | QIODevice::Unbuffered);
        if (response.delay >= 0)
            QTimer::singleShot(response.delay, this, [this]() { finish(); });
    }
    void abort() override {
        if (isFinished()) return;
        setError(OperationCanceledError, "raw internal cancellation");
        setFinished(true);
        emit finished();
    }
    qint64 bytesAvailable() const override {
        return m_response.body.size() - m_offset + QNetworkReply::bytesAvailable();
    }
protected:
    qint64 readData(char *data, qint64 maxSize) override {
        const qint64 count = qMin(maxSize, qint64(m_response.body.size()) - m_offset);
        if (count <= 0) return -1;
        std::memcpy(data, m_response.body.constData() + m_offset, size_t(count));
        m_offset += count;
        return count;
    }
private:
    void finish() {
        if (isFinished()) return;
        if (m_response.error != NoError)
            setError(m_response.error, "raw internal network error");
        setFinished(true);
        emit readyRead();
        emit finished();
    }
    Response m_response;
    qint64 m_offset = 0;
};

class FakeNetwork : public QNetworkAccessManager {
public:
    QQueue<Response> responses;
    QList<QNetworkRequest> requests;
protected:
    QNetworkReply *createRequest(Operation, const QNetworkRequest &request, QIODevice *) override {
        if (responses.isEmpty()) qFatal("Unexpected network request");
        requests.append(request);
        return new FakeReply(request, responses.dequeue(), this);
    }
};

static QByteArray weapons(const char *name = "Red Tape", bool schema = true) {
    QJsonObject weapon{{"name", name}, {"hash", "123"}, {"weaponType", "Scout Rifle"}};
    if (schema) weapon.insert("antiChampionType", QJsonValue::Null);
    return QJsonDocument(QJsonObject{{"success", true}, {"weapons", QJsonArray{weapon}}}).toJson();
}
static QByteArray release() {
    return R"({"tag_name":"v99.0.0","html_url":"https://github.com/godrolltv/app/releases/tag/v99.0.0","assets":[]})";
}

class NetworkFailureTests : public QObject {
    Q_OBJECT
private slots:
    void init() {
        LauncherSettings settings;
        QCOMPARE(settings.format(), QSettings::IniFormat);
        QCOMPARE(settings.fileName(), isolatedLauncherSettingsPath());
        QVERIFY(!settings.fallbacksEnabled());
        settings.clear();
        settings.sync();
        QCOMPARE(settings.status(), QSettings::NoError);
    }

    void updateTimeoutAndRecovery() {
        FakeNetwork network;
        network.responses.enqueue({{}, 0, QNetworkReply::NoError, -1});
        network.responses.enqueue({release()});
        UpdateChecker checker(nullptr, &network, 40);
        QSignalSpy failed(&checker, &UpdateChecker::updateCheckFailed);
        QSignalSpy completed(&checker, &UpdateChecker::updateCheckComplete);
        checker.checkForUpdates();
        checker.checkForUpdates(); // Do not create competing checks.
        QCOMPARE(network.requests.size(), 1);
        QCOMPARE(network.requests.first().url(), QUrl("https://godroll.tv/app/update"));
        QCOMPARE(network.requests.first().rawHeader("Accept"), QByteArray("application/json"));
        QCOMPARE(network.requests.first().rawHeader("Cache-Control"), QByteArray("no-cache, no-store"));
        QCOMPARE(network.requests.first().attribute(QNetworkRequest::CacheLoadControlAttribute).toInt(),
                 int(QNetworkRequest::AlwaysNetwork));
        QTRY_COMPARE(failed.count(), 1);
        QVERIFY(checker.checkError().contains("too long"));
        checker.checkForUpdates();
        QVERIFY(checker.checkError().isEmpty());
        QTRY_COMPARE(completed.count(), 1);
        QVERIFY(!checker.checking());
        QVERIFY(checker.updateAvailable());
        QTest::qWait(60);
        QCOMPARE(failed.count(), 1);
    }
    void backgroundChecksStopAfterThreeRetriesAndWaitForFocus() {
        FakeNetwork network;
        for (int i = 0; i < 4; ++i)
            network.responses.enqueue({"offline"});
        network.responses.enqueue({"offline"});
        network.responses.enqueue({release()});
        UpdateChecker checker(nullptr, &network, 1000, 20, 300);
        checker.checkForUpdatesIfNeeded();
        QTRY_VERIFY(network.requests.size() >= 4 && !checker.checking());
        checker.checkForUpdatesIfNeeded();
        QVERIFY(!checker.checking());
        QTest::qWait(350);
        QCOMPARE(network.requests.size(), 4); // No fifth attempt or idle polling.
        checker.checkForUpdatesIfNeeded();
        QTRY_VERIFY(checker.updateAvailable());
        QCOMPARE(network.requests.size(), 6);
        checker.checkForUpdatesIfNeeded();
        QVERIFY(!checker.checking());
    }

    void manualCheckCancelsPendingAutomaticRetry() {
        FakeNetwork network;
        network.responses.enqueue({"offline"});
        network.responses.enqueue({release()});
        UpdateChecker checker(nullptr, &network, 1000, 120);
        checker.checkForUpdatesIfNeeded();
        QTRY_VERIFY(!checker.checking());
        checker.checkForUpdates();
        QTRY_VERIFY(checker.updateAvailable());
        QTest::qWait(150);
        QCOMPARE(network.requests.size(), 2);
    }

    void skippedUpdateDoesNotHideNextRelease() {
        FakeNetwork network;
        network.responses.enqueue({release()});
        network.responses.enqueue({release()});
        network.responses.enqueue({release().replace("99.0.0", "99.0.1")});
        UpdateChecker checker(nullptr, &network);
        checker.checkForUpdates();
        QTRY_VERIFY(checker.updateAvailable());
        checker.skipVersion(checker.latestVersion());
        QVERIFY(!checker.shouldNotifyUpdate());
        checker.checkForUpdates();
        QTRY_VERIFY(!checker.checking());
        QVERIFY(checker.updateAvailable());
        QVERIFY(!checker.canReinstall());
        QVERIFY(!checker.shouldNotifyUpdate());
        checker.checkForUpdates();
        QTRY_VERIFY(checker.shouldNotifyUpdate());
        QCOMPARE(checker.latestVersion(), QString("99.0.1"));
    }

    void reinstallRequiresSameVersion() {
        const auto original = QCoreApplication::applicationVersion();
        const auto restore = qScopeGuard([original] { QCoreApplication::setApplicationVersion(original); });
        QCoreApplication::setApplicationVersion("99.0.0");
        FakeNetwork network;
        network.responses.enqueue({release()});
        network.responses.enqueue({release().replace("99.0.0", "98.0.0")});
        UpdateChecker checker(nullptr, &network);
        checker.checkForUpdates();
        QTRY_VERIFY(checker.canReinstall());
        checker.checkForUpdates();
        QTRY_VERIFY(!checker.checking());
        QVERIFY(!checker.canReinstall());
        QVERIFY(!checker.updateAvailable());
        checker.downloadAndInstall();
        QVERIFY(!checker.downloading());
    }

    void transferFailures_data() {
        QTest::addColumn<QString>("stage");
        QTest::newRow("checksum timeout") << "checksum";
        QTest::newRow("zip stalls after checksum recovery") << "zip";
        QTest::newRow("cached digest mismatch") << "mismatch";
    }

    void transferFailures() {
        QFETCH(QString, stage);
        const auto file = QUuid::createUuid().toByteArray(QUuid::WithoutBraces) + ".zip";
        const QByteArray hash(64, 'a');
        const auto asset = [](const QByteArray &name) {
            return QJsonObject{{"name", QString::fromLatin1(name)},
                               {"browser_download_url", "https://example.test/" + QString::fromLatin1(name)}};
        };
        auto zip = asset(file);
        zip.insert("digest", "sha256:" + QString::fromLatin1(hash));
        auto metadata = QJsonDocument::fromJson(release()).object();
        metadata.insert("assets", QJsonArray{zip, asset(file + ".sha256")});
        FakeNetwork network;
        network.responses.enqueue({QJsonDocument(metadata).toJson()});
        const Response stalled{{}, 0, QNetworkReply::NoError, -1};
        if (stage == "mismatch") {
            network.responses.enqueue({QByteArray(64, 'b') + "  " + file});
        } else {
            if (stage == "zip") {
                network.responses.enqueue(stalled);
                network.responses.enqueue({hash + "  " + file});
            }
            for (int i = 0; i < 3; ++i) network.responses.enqueue(stalled);
        }
        UpdateChecker checker(nullptr, &network, 40);
        QSignalSpy failed(&checker, &UpdateChecker::downloadFailed);
        QStringList stages;
        connect(&checker, &UpdateChecker::statusTextChanged, this, [&] { stages << checker.statusText(); });
        checker.checkForUpdates();
        QTRY_VERIFY(checker.updateAvailable());
        checker.downloadAndInstall();
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 2500);
        if (stage == "zip") QVERIFY(stages.contains("Downloading..."));
        QVERIFY(!checker.downloading());
        QVERIFY(network.responses.isEmpty());
        if (stage == "mismatch") QVERIFY(failed.first().first().toString().contains("don't match"));
    }

    void malformedUpdate_data() {
        QTest::addColumn<QByteArray>("body");
        QTest::newRow("html") << QByteArray("<html>Unavailable</html>");
        QTest::newRow("empty-object") << QByteArray("{}");
        QTest::newRow("bad-version") << QByteArray(R"({"tag_name":"oops","assets":[]})");
    }
    void malformedUpdate() {
        QFETCH(QByteArray, body);
        FakeNetwork network;
        network.responses.enqueue({body});
        UpdateChecker checker(nullptr, &network);
        QSignalSpy failed(&checker, &UpdateChecker::updateCheckFailed);
        QSignalSpy completed(&checker, &UpdateChecker::updateCheckComplete);
        checker.checkForUpdates();
        QTRY_COMPARE(failed.count(), 1);
        QVERIFY(!checker.checking());
        QVERIFY(!checker.checkError().isEmpty());
        QCOMPARE(completed.count(), 0);
    }
    void refreshKeepsLastData_data() {
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<int>("error");
        QTest::addColumn<int>("delay");
        QTest::newRow("timeout") << QByteArray() << int(QNetworkReply::NoError) << -1;
        QTest::newRow("offline") << QByteArray() << int(QNetworkReply::HostNotFoundError) << 0;
        QTest::newRow("bad-json") << QByteArray("bad json") << int(QNetworkReply::NoError) << 0;
        QTest::newRow("wrong-array-type") << QByteArray(R"({"success":true,"weapons":{}})") << int(QNetworkReply::NoError) << 0;
        QTest::newRow("empty-array") << QByteArray(R"({"success":true,"weapons":[]})") << int(QNetworkReply::NoError) << 0;
    }
    void refreshKeepsLastData() {
        QFETCH(QByteArray, body); QFETCH(int, error); QFETCH(int, delay);
        FakeNetwork network;
        network.responses.enqueue({weapons()});
        network.responses.enqueue({body, 200, QNetworkReply::NetworkError(error), delay});
        network.responses.enqueue({weapons("Red Tape New")});
        WeaponLoader loader(nullptr, &network, 200, 40);
        WeaponSearchModel model;
        connect(&loader, &WeaponLoader::weaponsLoaded, &model, &WeaponSearchModel::setWeapons);
        QSignalSpy loaded(&loader, &WeaponLoader::weaponsLoaded);
        QSignalSpy failed(&loader, &WeaponLoader::loadFailed);
        QSignalSpy refreshed(&loader, &WeaponLoader::reloadFinished);
        int callbacks = 0;
        loader.loadWeapons([&](const QJsonArray &) { callbacks++; }, 0);
        QTRY_COMPARE(loaded.count(), 1);
        model.setSearchQuery("red tape");
        QCOMPARE(model.rowCount(), 1);
        loader.reload();
        loader.reload();
        QTRY_COMPARE(refreshed.count(), 1);
        QCOMPARE(refreshed[0][0].toBool(), false);
        QCOMPARE(loaded.count(), 1);
        QCOMPARE(failed.count(), 0);
        QCOMPARE(callbacks, 1);
        QCOMPARE(model.searchQuery(), QString("red tape"));
        QCOMPARE(model.data(model.index(0), WeaponSearchModel::NameRole).toString(), QString("Red Tape"));
        loader.reload();
        QTRY_COMPARE(refreshed.count(), 2);
        QCOMPARE(refreshed[1][0].toBool(), true);
        QCOMPARE(model.data(model.index(0), WeaponSearchModel::NameRole).toString(), QString("Red Tape New"));
    }
    void oldSchemaRefreshIsBounded() {
        FakeNetwork network;
        network.responses.enqueue({weapons()});
        network.responses.enqueue({weapons("Old", false)});
        network.responses.enqueue({weapons("Old", false)});
        WeaponLoader loader(nullptr, &network, 200, 100);
        QSignalSpy loaded(&loader, &WeaponLoader::weaponsLoaded);
        QSignalSpy refreshed(&loader, &WeaponLoader::reloadFinished);
        loader.loadWeapons({}, 0);
        QTRY_COMPARE(loaded.count(), 1);
        loader.reload();
        QTRY_COMPARE(refreshed.count(), 1);
        QCOMPARE(refreshed[0][0].toBool(), false);
        QCOMPARE(loaded.count(), 1);
        QCOMPARE(network.requests.size(), 3);
        QVERIFY(network.requests.last().url().query().contains("refresh="));
    }
    void bootFailureStillReportsAndCompletesCallback() {
        FakeNetwork network;
        network.responses.enqueue({"bad json"});
        WeaponLoader loader(nullptr, &network);
        QSignalSpy failed(&loader, &WeaponLoader::loadFailed);
        int callbacks = 0;
        loader.loadWeapons([&](const QJsonArray &data) { QVERIFY(data.isEmpty()); callbacks++; }, 0);
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(callbacks, 1);
    }
    void supersededReplyDoesNotDisableWatchdog() {
        FakeNetwork network;
        network.responses.enqueue({{}, 0, QNetworkReply::NoError, -1});
        network.responses.enqueue({{}, 0, QNetworkReply::NoError, -1});
        WeaponLoader loader(nullptr, &network, 40, 40);
        QSignalSpy failed(&loader, &WeaponLoader::loadFailed);
        int oldCallbacks = 0;
        int currentCallbacks = 0;
        loader.loadWeapons([&](const QJsonArray &) { oldCallbacks++; }, 0);
        loader.loadWeapons([&](const QJsonArray &) { currentCallbacks++; }, 0);
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(oldCallbacks, 0);
        QCOMPARE(currentCallbacks, 1);
    }
};

QTEST_GUILESS_MAIN(NetworkFailureTests)
#include "network_failure_tests.moc"
