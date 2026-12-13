#pragma once
#include <QObject>
#include <QTimer>
#include <QUrl>

#include "linkmodel.h"

class IwdManager;
class NetworkdManager;
class QNetworkAccessManager;
class QNetworkReply;

// Process-wide network state in plasma-nm's terms, computed from iwd and
// systemd-networkd, plus a NetworkManager-style connectivity probe.
// Shared by the org.kde.plasma.networkmanagement compatibility types.
class NmCompatState : public QObject
{
    Q_OBJECT

public:
    // Same values as NetworkManager::Connectivity
    enum Connectivity { UnknownConnectivity = 0, NoConnectivity = 1, Portal = 2, Limited = 3, Full = 4 };

    static NmCompatState *instance();
    explicit NmCompatState(QObject *parent = nullptr); // tests may create their own

    int connectivity() const { return m_connectivity; }
    QString activeConnections() const { return m_activeConnections; }
    bool connecting() const { return m_connecting; }
    QString icon() const { return m_icon; } // without -limited suffix
    QString tooltipIcon() const { return m_tooltipIcon; }
    QUrl checkUrl() const { return m_checkUrl; }
    QString unknownReason() const;

    // Probe again now (also runs on every state change and every Interval seconds).
    void recheck();

    // Settings file: $XDG_CONFIG_HOME/plasma-iwd-networkd.ini, then /etc/xdg/plasma-iwd-networkd.ini
    //   [Connectivity] Enabled=true  Uri=...  Response=...  Interval=300
    void reloadSettings();

    static QString wirelessIcon(int strength, QString *tooltip);

    // The decision logic, separated from D-Bus for testing.
    enum class Level { Unavailable, None, LinkLocal, Routable };
    struct Inputs {
        bool networkdAvailable = false;
        QList<LinkItem> links; // managed, non-loopback links
        QString iwdInterface;
        QString iwdState; // connected, connecting, ...
        bool iwdBusy = false;
        QString iwdConnectedName;
        int iwdStrength = 0;
        bool iwdHasDevice = false;
        bool iwdWifiEnabled = false;
        int connectivity = UnknownConnectivity;
    };
    struct Outputs {
        Level level = Level::Unavailable;
        bool connecting = false;
        QString activeConnections;
        QString icon;
        QString tooltipIcon;
    };
    static Outputs evaluate(const Inputs &in);

Q_SIGNALS:
    void connectivityChanged();
    void activeConnectionsChanged();
    void connectingChanged();
    void iconChanged();

private:
    void update();
    void probeFinished(QNetworkReply *reply);
    void setConnectivity(int c);

    IwdManager *m_iwd;
    NetworkdManager *m_networkd;
    QNetworkAccessManager *m_nam;
    QNetworkReply *m_probe = nullptr;
    QTimer m_debounce;
    QTimer m_interval;
    bool m_checkEnabled = true;
    QUrl m_checkUrl;
    QByteArray m_checkResponse;
    Level m_level = Level::Unavailable;

    int m_connectivity = UnknownConnectivity;
    QString m_activeConnections;
    bool m_connecting = false;
    QString m_icon = QStringLiteral("network-unavailable");
    QString m_tooltipIcon = QStringLiteral("network-wired");
};
