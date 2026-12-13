#pragma once
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QHash>
#include <QObject>
#include <QTimer>
#include <QUrl>

#include "dbustypes.h"
#include "networkmodel.h"

class QDBusPendingCallWatcher;
class QDBusServiceWatcher;

// Talks to iwd (net.connman.iwd) on the system bus and exposes the first
// station device: radio power, scan results, connect/disconnect/forget and
// passphrase prompts through IwdAgent.
class IwdManager : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY availableChanged)
    Q_PROPERTY(bool hasDevice READ hasDevice NOTIFY deviceChanged)
    Q_PROPERTY(QString interfaceName READ interfaceName NOTIFY deviceChanged)
    Q_PROPERTY(QString adapterModel READ adapterModel NOTIFY deviceChanged)
    Q_PROPERTY(bool wifiEnabled READ wifiEnabled WRITE setWifiEnabled NOTIFY wifiEnabledChanged)
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
    Q_PROPERTY(QString connectedName READ connectedName NOTIFY stateChanged)
    Q_PROPERTY(int connectedStrength READ connectedStrength NOTIFY stateChanged)
    Q_PROPERTY(bool connectedSecured READ connectedSecured NOTIFY stateChanged)
    Q_PROPERTY(QString busyPath READ busyPath NOTIFY busyChanged)
    Q_PROPERTY(QString pendingPassphrasePath READ pendingPassphrasePath NOTIFY pendingPassphraseChanged)
    // "passphrase", "userpass", "password", "keypass" or "" (see IwdAgent::Kind)
    Q_PROPERTY(QString pendingRequestKind READ pendingRequestKind NOTIFY pendingPassphraseChanged)
    Q_PROPERTY(QString pendingUser READ pendingUser NOTIFY pendingPassphraseChanged)
    // Network whose 802.1X profile is being saved through the root helper
    Q_PROPERTY(QString provisioningPath READ provisioningPath NOTIFY provisioningChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(NetworkModel *networks READ networks CONSTANT)

public:
    explicit IwdManager(QObject *parent = nullptr);
    // Read-only users (status indicators) must not register as iwd's agent.
    IwdManager(bool registerAgent, QObject *parent);

    bool available() const { return m_available; }
    bool hasDevice() const { return !m_devicePath.isEmpty(); }
    QString interfaceName() const;
    QString adapterModel() const;
    bool wifiEnabled() const;
    void setWifiEnabled(bool enabled);
    QString state() const;
    bool scanning() const;
    QString connectedName() const;
    int connectedStrength() const;
    bool connectedSecured() const;
    QString busyPath() const { return m_busyPath; }
    QString pendingPassphrasePath() const;
    QString pendingRequestKind() const;
    QString pendingUser() const;
    QString provisioningPath() const { return m_provisioningPath; }
    QString lastError() const { return m_lastError; }
    NetworkModel *networks() const { return m_model; }

    Q_INVOKABLE void scan();
    Q_INVOKABLE void connectNetwork(const QString &networkPath);
    Q_INVOKABLE void disconnectNetwork();
    Q_INVOKABLE void forget(const QString &networkPath);
    Q_INVOKABLE void setAutoConnect(const QString &networkPath, bool enabled);
    Q_INVOKABLE void connectHidden(const QString &ssid);
    Q_INVOKABLE void providePassphrase(const QString &passphrase);
    Q_INVOKABLE void cancelPassphrase();
    // Answer an 802.1X request (user is used for "userpass").
    Q_INVOKABLE void provideCredentials(const QString &user, const QString &secret);

    // 802.1X provisioning: settings keys as in EnterpriseProfile::toVariantMap()
    Q_INVOKABLE QString validateEnterprise(const QString &networkPath, const QVariantMap &settings) const;
    Q_INVOKABLE void saveEnterprise(const QString &networkPath, const QVariantMap &settings);
    Q_INVOKABLE QStringList phase2Methods(const QString &method) const;
    Q_INVOKABLE bool hasSystemCaBundle() const;
    // Reads a PEM or DER CA file as the user: {pem, summary} or {error}
    Q_INVOKABLE QVariantMap readCertificate(const QUrl &file) const;
    Q_INVOKABLE void clearError();

Q_SIGNALS:
    void availableChanged();
    void deviceChanged();
    void wifiEnabledChanged();
    void stateChanged();
    void scanningChanged();
    void busyChanged();
    void pendingPassphraseChanged();
    void lastErrorChanged();
    void connected(const QString &networkName);
    void provisioningChanged();

private Q_SLOTS:
    void onInterfacesAdded(const QDBusObjectPath &path, const InterfaceProps &interfaces);
    void onInterfacesRemoved(const QDBusObjectPath &path, const QStringList &interfaces);
    void onPropertiesChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated, const QDBusMessage &message);

private:
    void serviceUp();
    void serviceDown();
    void pickDevice();
    void refreshNetworks();
    void rebuildModel();
    void registerAgent();
    void setError(const QString &error);
    void setBusy(const QString &path);
    QVariant prop(const QString &path, const QString &interface, const QString &name) const;
    QString pathProp(const QString &path, const QString &interface, const QString &name) const;
    QString stationPath() const;
    void call(const QString &path, const QString &interface, const QString &method, const QVariantList &args,
              std::function<void(const QDBusMessage &)> onReply, int timeout = -1);
    void setProperty(const QString &path, const QString &interface, const QString &name, const QVariant &value);
    QString describeError(const QDBusMessage &reply, const QString &networkName) const;

    QDBusServiceWatcher *m_watcher;
    NetworkModel *m_model;
    QTimer m_refreshTimer;
    bool m_available = false;
    QHash<QString, InterfaceProps> m_objects; // object path -> interface -> properties
    QString m_devicePath;
    QString m_adapterPath;
    QList<QPair<QString, int>> m_ordered; // GetOrderedNetworks result
    QString m_busyPath;
    QString m_userCanceledPath;
    QString m_lastError;
    bool m_wasScanning = false;
    bool m_registerAgent = true;
    QString m_provisioningPath;
    QString m_connectAfterSave; // connect once iwd has picked up the new profile
    QTimer m_saveTimeout;
};
