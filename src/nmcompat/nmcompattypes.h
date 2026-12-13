#pragma once
// org.kde.plasma.networkmanagement compatibility types: the parts of
// plasma-nm's QML API that desktop packages use (plasma-welcome uses
// NetworkStatus and ConnectionIcon), with the same names, values and
// behaviour, backed by iwd + systemd-networkd. Not provided: NetworkModel,
// Handler and the other connection-editing types, which only plasma-nm's own
// applet and the mobile/bigscreen shells use.
#include <QObject>
#include <QUrl>
#include <qqmlregistration.h>

class NetworkStatus : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString activeConnections READ activeConnections NOTIFY activeConnectionsChanged)
    Q_PROPERTY(QUrl networkCheckUrl READ networkCheckUrl NOTIFY networkCheckUrlChanged)
    // NetworkManager::Connectivity: 0 unknown, 1 none, 2 portal, 3 limited, 4 full
    Q_PROPERTY(int connectivity READ connectivity NOTIFY connectivityChanged)

public:
    explicit NetworkStatus(QObject *parent = nullptr);
    QString activeConnections() const;
    QUrl networkCheckUrl() const;
    int connectivity() const;
    Q_INVOKABLE QString checkUnknownReason() const;

Q_SIGNALS:
    void activeConnectionsChanged(const QString &activeConnections);
    void connectivityChanged(int connectivity);
    void networkCheckUrlChanged();
};

class ConnectionIcon : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool connecting READ connecting NOTIFY connectingChanged)
    Q_PROPERTY(QString connectionIcon READ connectionIcon NOTIFY connectionIconChanged)
    Q_PROPERTY(QString connectionTooltipIcon READ connectionTooltipIcon NOTIFY connectionTooltipIconChanged)
    // Set by the user (usually from NetworkStatus.connectivity); adds "-limited" to the icon
    Q_PROPERTY(int connectivity READ connectivity WRITE setConnectivity NOTIFY connectivityChanged)

public:
    explicit ConnectionIcon(QObject *parent = nullptr);
    bool connecting() const;
    QString connectionIcon() const;
    QString connectionTooltipIcon() const;
    int connectivity() const { return m_connectivity; }
    void setConnectivity(int connectivity);

Q_SIGNALS:
    void connectingChanged(bool connecting);
    void connectionIconChanged(const QString &icon);
    void connectionTooltipIconChanged(const QString &icon);
    void connectivityChanged(int connectivity);

private:
    int m_connectivity = 0;
};

// Same enumerations and values as plasma-nm's Enums
class Enums : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("")
public:
    enum ConnectionStatus { UnknownState = 0, Activating, Activated, Deactivating, Deactivated };
    Q_ENUM(ConnectionStatus)
    enum ConnectionType { UnknownConnectionType = 0, Adsl, Bluetooth, Bond, Bridge, Cdma, Gsm, Infiniband, OLPCMesh, Pppoe, Vlan, Vpn, Wimax, Wired, Wireless };
    Q_ENUM(ConnectionType)
    enum SecurityType {
        UnknownSecurity = -1,
        NoneSecurity = 0,
        StaticWep,
        DynamicWep,
        Leap,
        WpaPsk,
        WpaEap,
        Wpa2Psk,
        Wpa2Eap,
        SAE,
        Wpa3SuiteB192,
        OWE,
    };
    Q_ENUM(SecurityType)
};
