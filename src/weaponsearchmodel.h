#ifndef WEAPONSEARCHMODEL_H
#define WEAPONSEARCHMODEL_H

#include <QObject>
#include <QAbstractListModel>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QUrl>
#include <functional>

class WeaponSearchModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(QString searchQuery READ searchQuery WRITE setSearchQuery NOTIFY searchQueryChanged)
    Q_PROPERTY(bool showLatestSeason READ showLatestSeason WRITE setShowLatestSeason NOTIFY showLatestSeasonChanged)
    Q_PROPERTY(bool autoShowLatestSeason READ autoShowLatestSeason WRITE setAutoShowLatestSeason NOTIFY autoShowLatestSeasonChanged)
    Q_PROPERTY(bool openInPWA READ openInPWA WRITE setOpenInPWA NOTIFY openInPWAChanged)
    Q_PROPERTY(bool automaticallyLoadGodroll READ automaticallyLoadGodroll WRITE setAutomaticallyLoadGodroll NOTIFY automaticallyLoadGodrollChanged)
    Q_PROPERTY(bool inAppBrowser READ inAppBrowser WRITE setInAppBrowser NOTIFY inAppBrowserChanged)
    Q_PROPERTY(bool customBrowserWindowAvailable READ customWindowAvailable CONSTANT)
    Q_PROPERTY(bool customBrowserWindow READ customBrowserWindow WRITE setCustomBrowserWindow NOTIFY customBrowserWindowChanged)
    Q_PROPERTY(bool hideBrowserHeader READ hideBrowserHeader WRITE setHideBrowserHeader NOTIFY hideBrowserHeaderChanged)
    Q_PROPERTY(bool tabbedBrowsing READ tabbedBrowsing WRITE setTabbedBrowsing NOTIFY tabbedBrowsingChanged)
    Q_PROPERTY(int browserWindowMargin READ windowMargin WRITE setWindowMargin NOTIFY browserAppearanceChanged)
    Q_PROPERTY(int browserWindowHorizontalMargin READ horizontalWindowMargin WRITE setHorizontalWindowMargin NOTIFY browserAppearanceChanged)
    Q_PROPERTY(bool browserMarginsLocked READ browserMarginsLocked WRITE setBrowserMarginsLocked NOTIFY browserMarginsLockedChanged)
    Q_PROPERTY(int browserWindowVerticalMargin READ verticalWindowMargin WRITE setVerticalWindowMargin NOTIFY browserAppearanceChanged)
    Q_PROPERTY(qreal browserWindowOpacity READ windowOpacity WRITE setWindowOpacity NOTIFY browserAppearanceChanged)
    Q_PROPERTY(QStringList activeSourceFilters READ activeSourceFilters NOTIFY activeSourceFiltersChanged)
    Q_PROPERTY(QVariantList activeTraitFilters READ activeTraitFilters NOTIFY activeTraitFiltersChanged)
    Q_PROPERTY(QVariantList activeBreakerFilters READ activeBreakerFilters NOTIFY activeBreakerFiltersChanged)

public:
    enum WeaponRoles {
        NameRole = Qt::UserRole + 1,
        HashRole,
        IconRole,
        WeaponTypeRole,
        FrameTypeRole,
        SeasonNumberRole,
        SeasonNameRole,
        MatchedFieldRole,  // Which field matched: "name", "weaponType", "frameType", "season", or ""
        IsHolofoilRole,
        IsExoticRole,
        DamageTypeRole,
        DamageTypeIconRole,
        AmmoTypeRole,
        AmmoTypeIconRole,
        IconWatermarkRole,
        IsTier3WeaponRole,
        IsTier5WeaponRole,
        TierTypeNameRole,
        HasAcceleratedAssaultRole,
        AntiChampionTypeRole,
        HasAntiChampionRole,
        AntiChampionLabelRole,
        AntiChampionDisplayNameRole,
        AntiChampionIconRole,
        AntiChampionDescriptionRole,
        AntiChampionSlugRole,
        AntiChampionOrderRole
    };

    explicit WeaponSearchModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString searchQuery() const { return m_searchQuery; }
    void setSearchQuery(const QString &query);

    bool showLatestSeason() const { return m_showLatestSeason; }
    void setShowLatestSeason(bool show);

    bool autoShowLatestSeason() const { return m_autoShowLatestSeason; }
    void setAutoShowLatestSeason(bool autoShow);

    bool openInPWA() const { return m_openInPWA; }
    bool automaticallyLoadGodroll() const { return m_automaticallyLoadGodroll; }
    void setAutomaticallyLoadGodroll(bool enabled);
    void setOpenInPWA(bool open);
    bool inAppBrowser() const { return m_inAppBrowser; }
    void setInAppBrowser(bool enabled);
    bool customWindowAvailable() const;
    bool customBrowserWindow() const { return m_customBrowserWindow; }
    void setCustomBrowserWindow(bool enabled);
    bool hideBrowserHeader() const;
    void setHideBrowserHeader(bool enabled);
    bool tabbedBrowsing() const;
    void setTabbedBrowsing(bool enabled);
    int windowMargin() const;
    int horizontalWindowMargin() const;
    bool browserMarginsLocked() const;
    void setBrowserMarginsLocked(bool locked);
    int verticalWindowMargin() const;
    void setHorizontalWindowMargin(int value);
    void setVerticalWindowMargin(int value);
    qreal windowOpacity() const;
    void setWindowMargin(int value);
    void setWindowOpacity(qreal value);

    QStringList activeSourceFilters() const { return m_activeSourceFilters; }
    QVariantList activeTraitFilters() const { return m_activeTraitFilters; }
    QVariantList activeBreakerFilters() const { return m_activeBreakerFilters; }

    void setWeapons(const QJsonArray &weapons);
    void setAppWindowOpener(std::function<bool(const QUrl &)> opener) { m_appWindowOpener = std::move(opener); }
    void setBrowserAppOpener(std::function<bool(const QUrl &)> opener) { m_browserAppOpener = std::move(opener); }
    void openPage(const QUrl &url, bool forceBrowser = false);

    Q_INVOKABLE void openWeapon(int index, bool forceBrowser, bool requestGodroll = false);
    Q_INVOKABLE void clearSearch();

signals:
    void weaponSelected();
    void browserMarginsLockedChanged();
    void searchQueryChanged();
    void showLatestSeasonChanged();
    void autoShowLatestSeasonChanged();
    void openInPWAChanged();
    void automaticallyLoadGodrollChanged();
    void inAppBrowserChanged();
    void customBrowserWindowChanged();
    void hideBrowserHeaderChanged();
    void tabbedBrowsingChanged();
    void browserAppearanceChanged();
    void activeSourceFiltersChanged();
    void activeTraitFiltersChanged();
    void activeBreakerFiltersChanged();
    void weaponsLoaded();

private:
    std::function<bool(const QUrl &)> m_appWindowOpener;
    std::function<bool(const QUrl &)> m_browserAppOpener;
    void filterWeapons();
    
    // Fuse.js-style fuzzy matching functions
    int fuzzyScore(const QString &text, const QString &query) const;
    double fuseFuzzyMatch(const QString &text, const QString &pattern) const;
    int levenshteinDistance(const QString &s1, const QString &s2) const;
    QString normalizeText(const QString &text) const;
    
    // Weapon name helpers
    QString getBaseWeaponName(const QString &name) const;  // Removes (Adept), (Harrowed), etc.
    bool isAdeptWeapon(const QJsonObject &weapon) const;   // Checks if weapon is adept (API field or name suffix)
    
    // Trait helpers
    void buildTraitList();  // Build unique trait list from all weapons
    QString findBestTraitMatch(const QString &partial) const;  // Fuzzy match trait name
    int getTraitColumn(const QString &traitName, const QJsonObject &weapon) const;  // Get column number for trait
    bool weaponHasTrait(const QJsonObject &weapon, const QString &traitName) const;

    QJsonArray m_allWeapons;
    QJsonArray m_filteredWeapons;
    QString m_searchQuery;
    int m_latestSeason = 0;
    bool m_showLatestSeason = false;
    bool m_autoShowLatestSeason = true;
    bool m_openInPWA = true;      // External Chrome app-mode preference.
    bool m_automaticallyLoadGodroll = false;
    bool m_inAppBrowser = true;
    bool m_customBrowserWindow = true;
    QStringList m_activeSourceFilters;  // Currently active source filter display names
    QVariantList m_activeTraitFilters;  // Currently active trait filters [{name: "Firefly", column: 3}, ...]
    QVariantList m_activeBreakerFilters; // Active -b filters using centralized presentation data
    QStringList m_allTraits;  // All unique trait names from weapons
};

#endif // WEAPONSEARCHMODEL_H
