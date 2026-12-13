#include "nmcompatstate.h"

#include "iwdmanager.h"
#include "linkmodel.h"
#include "networkdmanager.h"

#include <KLocalizedString>
#include <QCoreApplication>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSettings>

namespace
{
bool isUp(const LinkItem &l)
{
    return l.operState != QLatin1String("off") && l.operState != QLatin1String("no-carrier") && !l.operState.isEmpty();
}
bool isWired(const LinkItem &l)
{
    return l.type == QLatin1String("ether") && l.kind.isEmpty();
}
bool isVirtualWired(const LinkItem &l)
{
    static const QStringList kinds{QStringLiteral("bridge"), QStringLiteral("bond"), QStringLiteral("vlan"), QStringLiteral("team")};
    return kinds.contains(l.kind);
}
// plasma-nm sorts active connections by type: wired, wireless, ..., WireGuard, VPN, other
int sortKey(const LinkItem &l)
{
    if (isWired(l))
        return 0;
    if (l.type == QLatin1String("wlan"))
        return 1;
    if (l.kind == QLatin1String("wireguard"))
        return 9;
    return 11;
}
QString typeLabel(const LinkItem &l)
{
    if (isWired(l))
        return i18nc("title of the interface widget in nm's popup", "Wired Ethernet");
    if (l.type == QLatin1String("wlan"))
        return i18nc("title of the interface widget in nm's popup", "Wi-Fi");
    if (l.kind == QLatin1String("wireguard"))
        return i18n("WireGuard");
    if (l.kind == QLatin1String("bridge"))
        return i18nc("title of the interface widget in nm's popup", "Virtual (bridge)");
    if (l.kind == QLatin1String("bond"))
        return i18nc("title of the interface widget in nm's popup", "Virtual (bond)");
    if (l.kind == QLatin1String("vlan"))
        return i18nc("title of the interface widget in nm's popup", "Virtual (vlan)");
    if (l.kind == QLatin1String("team"))
        return i18nc("title of the interface widget in nm's popup", "Virtual (team)");
    return l.name;
}
}

NmCompatState *NmCompatState::instance()
{
    static NmCompatState *s = new NmCompatState(QCoreApplication::instance());
    return s;
}

NmCompatState::NmCompatState(QObject *parent)
    : QObject(parent)
    , m_iwd(new IwdManager(false, this))
    , m_networkd(new NetworkdManager(this))
    , m_nam(new QNetworkAccessManager(this))
{
    m_nam->setRedirectPolicy(QNetworkRequest::ManualRedirectPolicy); // a redirect means a captive portal
    reloadSettings();

    m_debounce.setSingleShot(true);
    m_debounce.setInterval(300);
    connect(&m_debounce, &QTimer::timeout, this, &NmCompatState::update);
    connect(&m_interval, &QTimer::timeout, this, &NmCompatState::recheck);

    auto schedule = [this] { m_debounce.start(); };
    connect(m_networkd, &NetworkdManager::stateChanged, this, schedule);
    connect(m_networkd, &NetworkdManager::availableChanged, this, schedule);
    connect(m_iwd, &IwdManager::stateChanged, this, schedule);
    connect(m_iwd, &IwdManager::busyChanged, this, schedule);
    connect(m_iwd, &IwdManager::wifiEnabledChanged, this, schedule);
    connect(m_iwd, &IwdManager::deviceChanged, this, schedule);
    update();
}

void NmCompatState::reloadSettings()
{
    QSettings s(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("plasma-iwd-networkd"));
    s.beginGroup(QStringLiteral("Connectivity"));
    // Same defaults as Arch's NetworkManager package (/usr/lib/NetworkManager/conf.d/20-connectivity.conf)
    m_checkEnabled = s.value(QStringLiteral("Enabled"), true).toBool();
    m_checkUrl = QUrl(s.value(QStringLiteral("Uri"), QStringLiteral("http://ping.archlinux.org/nm-check.txt")).toString());
    m_checkResponse = s.value(QStringLiteral("Response"), QStringLiteral("NetworkManager is online")).toString().toUtf8();
    m_interval.setInterval(std::max(30, s.value(QStringLiteral("Interval"), 300).toInt()) * 1000);
    if (!m_checkUrl.isValid() || m_checkUrl.isEmpty())
        m_checkEnabled = false;
}

QString NmCompatState::unknownReason() const
{
    if (!m_networkd->available())
        return i18nc("@info:status", "systemd-networkd service is not running");
    return i18nc("global connection state", "Unknown");
}

QString NmCompatState::wirelessIcon(int strength, QString *tooltip)
{
    // ConnectionIcon::setWirelessIconForSignalStrength in plasma-nm
    int iconStrength = 100;
    QString tip = QStringLiteral("network-wireless-connected-100");
    if (strength == 0) {
        iconStrength = 0;
        tip = QStringLiteral("network-wireless-connected-00");
    } else if (strength < 20) {
        iconStrength = 20;
        tip = QStringLiteral("network-wireless-connected-20");
    } else if (strength < 40) {
        iconStrength = 40;
        tip = QStringLiteral("network-wireless-connected-40");
    } else if (strength < 60) {
        iconStrength = 60;
        tip = QStringLiteral("network-wireless-connected-60");
    } else if (strength < 80) {
        iconStrength = 80;
        tip = QStringLiteral("network-wireless-connected-80");
    }
    if (tooltip)
        *tooltip = tip;
    return QStringLiteral("network-wireless-%1").arg(iconStrength);
}

NmCompatState::Outputs NmCompatState::evaluate(const Inputs &in)
{
    Outputs out;
    QList<LinkItem> links = in.links;
    std::stable_sort(links.begin(), links.end(), [](const LinkItem &a, const LinkItem &b) { return sortKey(a) < sortKey(b); });
    const bool iwdConnecting = in.iwdState == QLatin1String("connecting") || in.iwdBusy;

    // --- level, for connectivity
    out.level = Level::None;
    if (!in.networkdAvailable) {
        out.level = Level::Unavailable;
    } else {
        for (const LinkItem &l : std::as_const(links)) {
            if (l.operState == QLatin1String("routable")) {
                out.level = Level::Routable;
                break;
            }
            if (l.operState == QLatin1String("degraded"))
                out.level = Level::LinkLocal;
        }
    }

    // --- connecting: iwd associating, or a link with carrier still being configured (DHCP)
    out.connecting = iwdConnecting;
    for (const LinkItem &l : std::as_const(links)) {
        if (l.adminState == QLatin1String("configuring") && isUp(l) && l.operState != QLatin1String("routable"))
            out.connecting = true;
    }

    // --- active connections text (NetworkStatus::changeActiveConnections in plasma-nm)
    QStringList lines;
    for (const LinkItem &l : std::as_const(links)) {
        const bool wlan = l.type == QLatin1String("wlan");
        const bool mine = wlan && l.name == in.iwdInterface;
        const QString name = mine && !in.iwdConnectedName.isEmpty() ? in.iwdConnectedName : (wlan && !l.ssid.isEmpty() ? l.ssid : l.name);
        QString status;
        if (mine && iwdConnecting) {
            status = i18n("Connecting to %1", name);
        } else if (l.operState == QLatin1String("routable") || l.operState == QLatin1String("degraded")) {
            switch (in.connectivity) {
            case NoConnectivity:
                status = i18n("Connected to %1 (no connectivity)", name);
                break;
            case Limited:
                status = i18n("Connected to %1 (limited connectivity)", name);
                break;
            case Portal:
                status = i18n("Connected to %1 (log in required)", name);
                break;
            default:
                status = i18n("Connected to %1", name);
            }
        } else if (l.adminState == QLatin1String("configuring") && isUp(l)) {
            status = i18n("Connecting to %1", name);
        } else {
            continue;
        }
        lines << QStringLiteral("%1: %2").arg(typeLabel(l), status);
    }
    out.activeConnections = lines.join(QLatin1Char('\n'));
    if (out.activeConnections.isEmpty()) {
        if (!in.networkdAvailable)
            out.activeConnections = i18nc("@info:status", "systemd-networkd service is not running");
        else if (out.connecting)
            out.activeConnections = i18nc("A network device is connecting to a network and there is no other available network connection", "Connecting");
        else
            out.activeConnections = i18nc("There is no active network connection", "Disconnected");
    }

    // --- icon (ConnectionIcon::setIcons / setDisconnectedIcon in plasma-nm)
    if (!in.networkdAvailable) {
        out.icon = QStringLiteral("network-unavailable");
        out.tooltipIcon = QStringLiteral("network-wired");
        return out;
    }
    for (const LinkItem &l : std::as_const(links)) {
        if (l.operState != QLatin1String("routable") && l.operState != QLatin1String("degraded"))
            continue;
        if (isWired(l) || (isVirtualWired(l) && isUp(l))) {
            out.icon = out.tooltipIcon = QStringLiteral("network-wired-activated");
            return out;
        }
        if (l.type == QLatin1String("wlan")) {
            const int strength = l.name == in.iwdInterface && in.iwdState == QLatin1String("connected") ? in.iwdStrength : 100;
            out.icon = wirelessIcon(strength, &out.tooltipIcon);
            return out;
        }
        // WireGuard and others don't decide the icon (as in plasma-nm)
    }
    if (std::any_of(links.cbegin(), links.cend(), [](const LinkItem &l) { return isWired(l) && isUp(l); })) {
        out.icon = QStringLiteral("network-wired-disconnected");
        out.tooltipIcon = QStringLiteral("network-wired");
    } else if (in.iwdHasDevice && in.iwdWifiEnabled) {
        out.icon = QStringLiteral("network-wireless-disconnected");
        out.tooltipIcon = QStringLiteral("network-wireless-connected-00");
    } else {
        out.icon = QStringLiteral("network-unavailable");
        out.tooltipIcon = QStringLiteral("network-wired");
    }
    return out;
}

void NmCompatState::update()
{
    Inputs in;
    in.networkdAvailable = m_networkd->available();
    in.links = m_networkd->links()->links(); // managed only: Docker's bridges are "routable" too
    in.iwdInterface = m_iwd->interfaceName();
    in.iwdState = m_iwd->state();
    in.iwdBusy = !m_iwd->busyPath().isEmpty();
    in.iwdConnectedName = m_iwd->connectedName();
    in.iwdStrength = m_iwd->connectedStrength();
    in.iwdHasDevice = m_iwd->hasDevice();
    in.iwdWifiEnabled = m_iwd->wifiEnabled();
    in.connectivity = m_connectivity;
    const Outputs out = evaluate(in);

    const bool levelChanged = out.level != m_level;
    m_level = out.level;
    if (out.connecting != m_connecting) {
        m_connecting = out.connecting;
        Q_EMIT connectingChanged();
    }
    if (out.icon != m_icon || out.tooltipIcon != m_tooltipIcon) {
        m_icon = out.icon;
        m_tooltipIcon = out.tooltipIcon;
        Q_EMIT iconChanged();
    }
    if (out.activeConnections != m_activeConnections) {
        m_activeConnections = out.activeConnections;
        Q_EMIT activeConnectionsChanged();
    }

    switch (m_level) {
    case Level::Unavailable:
        m_interval.stop();
        setConnectivity(UnknownConnectivity);
        break;
    case Level::None:
        m_interval.stop();
        setConnectivity(NoConnectivity);
        break;
    case Level::LinkLocal:
        m_interval.stop();
        setConnectivity(Limited);
        break;
    case Level::Routable:
        if (!m_checkEnabled) {
            setConnectivity(Full); // like NetworkManager with the check disabled
        } else if (levelChanged || m_connectivity == UnknownConnectivity || m_connectivity == NoConnectivity) {
            recheck();
        }
        if (m_checkEnabled && !m_interval.isActive())
            m_interval.start();
        break;
    }
}

void NmCompatState::recheck()
{
    if (m_level != Level::Routable || !m_checkEnabled)
        return;
    if (m_probe)
        m_probe->abort();
    QNetworkRequest req(m_checkUrl);
    req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    req.setRawHeader("Cache-Control", "no-cache");
    req.setTransferTimeout(15 * 1000);
    m_probe = m_nam->get(req);
    QNetworkReply *reply = m_probe;
    connect(reply, &QNetworkReply::finished, this, [this, reply] { probeFinished(reply); });
}

void NmCompatState::probeFinished(QNetworkReply *reply)
{
    reply->deleteLater();
    if (reply != m_probe)
        return;
    m_probe = nullptr;
    if (reply->error() == QNetworkReply::OperationCanceledError && m_level != Level::Routable)
        return;
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 0) {
        // no HTTP answer at all (DNS, timeout, refused): connected but no internet
        setConnectivity(m_level == Level::Routable ? Limited : NoConnectivity);
        return;
    }
    const QByteArray body = reply->read(4096);
    // NetworkManager: the expected response must prefix the body of a 200 reply;
    // anything else (redirect, login page) is a captive portal.
    setConnectivity(status == 200 && body.startsWith(m_checkResponse) ? Full : Portal);
}

void NmCompatState::setConnectivity(int c)
{
    if (c == m_connectivity)
        return;
    m_connectivity = c;
    Q_EMIT connectivityChanged();
    m_debounce.start(); // activeConnections text depends on connectivity
}
