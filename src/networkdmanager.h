#pragma once
#include <QDBusMessage>
#include <QObject>
#include <QTimer>

#include "linkmodel.h"

class QDBusServiceWatcher;

// Reads systemd-networkd (org.freedesktop.network1) state via Manager.Describe()
// and offers the per-link actions networkctl has (renew, reconfigure).
class NetworkdManager : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY availableChanged)
    Q_PROPERTY(QString operationalState READ operationalState NOTIFY stateChanged)
    Q_PROPERTY(QString onlineState READ onlineState NOTIFY stateChanged)
    Q_PROPERTY(bool wiredConnected READ wiredConnected NOTIFY stateChanged)
    Q_PROPERTY(bool showUnmanaged READ showUnmanaged WRITE setShowUnmanaged NOTIFY showUnmanagedChanged)
    Q_PROPERTY(LinkModel *links READ links CONSTANT)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    // An IP-settings save or reset is waiting for the root helper.
    Q_PROPERTY(bool savingSettings READ savingSettings NOTIFY savingSettingsChanged)
    // Bumped after every refresh, so QML bindings that call addressesFor()/linkFor() re-evaluate.
    Q_PROPERTY(int revision READ revision NOTIFY stateChanged)

public:
    explicit NetworkdManager(QObject *parent = nullptr);

    bool available() const { return m_available; }
    QString operationalState() const { return m_operState; }
    QString onlineState() const { return m_onlineState; }
    bool wiredConnected() const;
    bool showUnmanaged() const { return m_showUnmanaged; }
    void setShowUnmanaged(bool show);
    LinkModel *links() const { return m_model; }
    QString lastError() const { return m_lastError; }
    int revision() const { return m_revision; }
    bool savingSettings() const { return m_savingSettings; }

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void renew(int ifindex);
    Q_INVOKABLE void reconfigure(int ifindex);
    Q_INVOKABLE QStringList addressesFor(const QString &ifname) const;
    Q_INVOKABLE QVariantMap linkFor(const QString &ifname) const;
    Q_INVOKABLE void clearError();

    // IP settings (NetworkProfile fields) for "wifi" + SSID or "wired". Adds
    // "custom" (the applet wrote a file for it) and "file" (the file in use).
    Q_INVOKABLE QVariantMap ipSettings(const QString &target, const QString &ssid) const;
    Q_INVOKABLE QString validateIpSettings(const QVariantMap &settings) const;
    // ifname: the link to apply the change to now ("" if the network is not in use).
    Q_INVOKABLE void saveIpSettings(const QVariantMap &settings, const QString &ifname);
    Q_INVOKABLE void resetIpSettings(const QString &target, const QString &ssid, const QString &ifname);
    // /etc/systemd/network, or $IWDNETWORKD_NETWORK_DIR (tests).
    static QString networkDir();

    // Exposed for tests: parse a Describe() JSON document.
    static QList<LinkItem> parseDescribe(const QByteArray &json, bool includeUnmanaged);
    // A managed, routable physical Ethernet NIC (virtual links have a Kind).
    static bool countsAsWired(const LinkItem &link);

Q_SIGNALS:
    void availableChanged();
    void stateChanged();
    void showUnmanagedChanged();
    void lastErrorChanged();
    void savingSettingsChanged();
    // A save or reset finished (ok is false on errors and cancellation).
    void ipSettingsDone(bool ok);

private Q_SLOTS:
    void onPropertiesChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated);

private:
    void linkAction(const QString &method, int ifindex);
    void setError(const QString &error);
    void runHelper(const QString &action, const QVariantMap &args);

    QDBusServiceWatcher *m_watcher;
    LinkModel *m_model;
    QTimer m_debounce;
    QList<LinkItem> m_all; // including unmanaged, for addressesFor()
    bool m_available = false;
    bool m_showUnmanaged = false;
    int m_revision = 0;
    QString m_operState;
    QString m_onlineState;
    QString m_lastError;
    bool m_savingSettings = false;
};
