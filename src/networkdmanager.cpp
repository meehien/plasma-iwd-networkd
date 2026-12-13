#include "networkdmanager.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusPendingCallWatcher>
#include <QDBusServiceWatcher>
#include <QDBusVariant>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace
{
const QString Service = QStringLiteral("org.freedesktop.network1");
const QString ManagerPath = QStringLiteral("/org/freedesktop/network1");
const QString IfManager = QStringLiteral("org.freedesktop.network1.Manager");
const QString IfProps = QStringLiteral("org.freedesktop.DBus.Properties");

QDBusConnection bus()
{
    return QDBusConnection::systemBus();
}

QString addressString(const QJsonObject &o, const QString &key)
{
    // networkd >= 254 adds "<key>String"; older versions only have the byte array.
    const QString s = o.value(key + QStringLiteral("String")).toString();
    if (!s.isEmpty())
        return s;
    const QJsonArray bytes = o.value(key).toArray();
    if (bytes.size() == 4) {
        return QHostAddress(quint32(bytes[0].toInt()) << 24 | quint32(bytes[1].toInt()) << 16 | quint32(bytes[2].toInt()) << 8
                            | quint32(bytes[3].toInt()))
            .toString();
    }
    if (bytes.size() == 16) {
        Q_IPV6ADDR a;
        for (int i = 0; i < 16; ++i)
            a[i] = quint8(bytes[i].toInt());
        return QHostAddress(a).toString();
    }
    return {};
}

QString macString(const QJsonArray &bytes)
{
    QStringList parts;
    for (const QJsonValue &b : bytes)
        parts << QStringLiteral("%1").arg(b.toInt(), 2, 16, QLatin1Char('0'));
    return parts.join(QLatin1Char(':'));
}
}

NetworkdManager::NetworkdManager(QObject *parent)
    : QObject(parent)
    , m_watcher(new QDBusServiceWatcher(Service, bus(), QDBusServiceWatcher::WatchForOwnerChange, this))
    , m_model(new LinkModel(this))
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(300);
    connect(&m_debounce, &QTimer::timeout, this, &NetworkdManager::refresh);

    connect(m_watcher, &QDBusServiceWatcher::serviceRegistered, this, &NetworkdManager::refresh);
    connect(m_watcher, &QDBusServiceWatcher::serviceUnregistered, this, [this] {
        m_available = false;
        m_all.clear();
        m_model->setLinks({});
        m_operState.clear();
        m_onlineState.clear();
        Q_EMIT availableChanged();
        Q_EMIT stateChanged();
    });

    // Manager and every link object emit PropertiesChanged on state changes.
    bus().connect(Service, QString(), IfProps, QStringLiteral("PropertiesChanged"), this,
                  SLOT(onPropertiesChanged(QString, QVariantMap, QStringList)));

    refresh();
}

void NetworkdManager::onPropertiesChanged(const QString &, const QVariantMap &, const QStringList &)
{
    m_debounce.start();
}

void NetworkdManager::refresh()
{
    if (!bus().interface()->isServiceRegistered(Service)) {
        if (m_available) {
            m_available = false;
            Q_EMIT availableChanged();
        }
        return;
    }
    auto *w = new QDBusPendingCallWatcher(bus().asyncCall(QDBusMessage::createMethodCall(Service, ManagerPath, IfManager, QStringLiteral("Describe"))), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [this, w] {
        w->deleteLater();
        const QDBusMessage reply = w->reply();
        if (reply.type() == QDBusMessage::ErrorMessage)
            return;
        const QByteArray json = reply.arguments().value(0).toString().toUtf8();
        m_all = parseDescribe(json, true);

        QList<LinkItem> shown;
        for (const LinkItem &l : std::as_const(m_all)) {
            if (l.type == QLatin1String("loopback"))
                continue;
            if (!m_showUnmanaged && l.adminState == QLatin1String("unmanaged"))
                continue;
            shown << l;
        }
        m_model->setLinks(shown);

        if (!m_available) {
            m_available = true;
            Q_EMIT availableChanged();
        }
        // Overall state comes from the Manager's properties.
        auto *pw = new QDBusPendingCallWatcher(
            bus().asyncCall([] {
                QDBusMessage m = QDBusMessage::createMethodCall(Service, ManagerPath, IfProps, QStringLiteral("GetAll"));
                m.setArguments({IfManager});
                return m;
            }()),
            this);
        connect(pw, &QDBusPendingCallWatcher::finished, this, [this, pw] {
            pw->deleteLater();
            const QVariantMap props = qdbus_cast<QVariantMap>(pw->reply().arguments().value(0));
            m_operState = props.value(QStringLiteral("OperationalState")).toString();
            m_onlineState = props.value(QStringLiteral("OnlineState")).toString();
            ++m_revision;
            Q_EMIT stateChanged();
        });
    });
}

QList<LinkItem> NetworkdManager::parseDescribe(const QByteArray &json, bool includeUnmanaged)
{
    QList<LinkItem> out;
    const QJsonArray ifaces = QJsonDocument::fromJson(json).object().value(QStringLiteral("Interfaces")).toArray();
    for (const QJsonValue &v : ifaces) {
        const QJsonObject o = v.toObject();
        LinkItem l;
        l.index = o.value(QStringLiteral("Index")).toInt();
        l.name = o.value(QStringLiteral("Name")).toString();
        l.type = o.value(QStringLiteral("Type")).toString();
        l.kind = o.value(QStringLiteral("Kind")).toString();
        l.adminState = o.value(QStringLiteral("AdministrativeState")).toString();
        if (l.adminState.isEmpty())
            l.adminState = o.value(QStringLiteral("SetupState")).toString();
        l.operState = o.value(QStringLiteral("OperationalState")).toString();
        l.onlineState = o.value(QStringLiteral("OnlineState")).toString();
        l.networkFile = o.value(QStringLiteral("NetworkFile")).toString();
        l.ssid = o.value(QStringLiteral("SSID")).toString();
        l.hwAddress = macString(o.value(QStringLiteral("HardwareAddress")).toArray());
        if (!includeUnmanaged && l.adminState == QLatin1String("unmanaged"))
            continue;

        // Global IPv4, then global IPv6, then link-local: networkd's order is arbitrary.
        QStringList global4, global6, local;
        for (const QJsonValue &a : o.value(QStringLiteral("Addresses")).toArray()) {
            const QJsonObject ao = a.toObject();
            QString s = QStringLiteral("%1/%2").arg(addressString(ao, QStringLiteral("Address"))).arg(ao.value(QStringLiteral("PrefixLength")).toInt());
            const QString src = ao.value(QStringLiteral("ConfigSource")).toString();
            if (!src.isEmpty() && src != QLatin1String("foreign"))
                s += QStringLiteral(" (%1)").arg(src);
            if (ao.value(QStringLiteral("ScopeString")).toString() == QLatin1String("link") || s.startsWith(QLatin1String("fe80:")))
                local << s;
            else
                (ao.value(QStringLiteral("Family")).toInt() == 2 ? global4 : global6) << s;
        }
        l.addresses = global4 + global6 + local;

        for (const QJsonValue &r : o.value(QStringLiteral("Routes")).toArray()) {
            const QJsonObject ro = r.toObject();
            if (ro.value(QStringLiteral("DestinationPrefixLength")).toInt() != 0 || ro.value(QStringLiteral("Table")).toInt() != 254)
                continue;
            const QString gw = addressString(ro, QStringLiteral("Gateway"));
            if (!gw.isEmpty() && !l.gateways.contains(gw))
                l.gateways << gw;
        }
        for (const QJsonValue &d : o.value(QStringLiteral("DNS")).toArray()) {
            const QString s = addressString(d.toObject(), QStringLiteral("Address"));
            if (!s.isEmpty())
                l.dns << s;
        }
        out << l;
    }
    return out;
}

bool NetworkdManager::countsAsWired(const LinkItem &l)
{
    return l.type == QLatin1String("ether") && l.kind.isEmpty() && l.adminState != QLatin1String("unmanaged")
        && l.operState == QLatin1String("routable");
}

bool NetworkdManager::wiredConnected() const
{
    return std::any_of(m_all.cbegin(), m_all.cend(), &NetworkdManager::countsAsWired);
}

void NetworkdManager::setShowUnmanaged(bool show)
{
    if (m_showUnmanaged == show)
        return;
    m_showUnmanaged = show;
    Q_EMIT showUnmanagedChanged();
    refresh();
}

QStringList NetworkdManager::addressesFor(const QString &ifname) const
{
    for (const LinkItem &l : m_all) {
        if (l.name == ifname)
            return l.addresses;
    }
    return {};
}

QVariantMap NetworkdManager::linkFor(const QString &ifname) const
{
    for (const LinkItem &l : m_all) {
        if (l.name == ifname) {
            return {
                {QStringLiteral("ifindex"), l.index},
                {QStringLiteral("operState"), l.operState},
                {QStringLiteral("adminState"), l.adminState},
                {QStringLiteral("addresses"), l.addresses},
                {QStringLiteral("gateways"), l.gateways},
                {QStringLiteral("dns"), l.dns},
                {QStringLiteral("networkFile"), l.networkFile},
            };
        }
    }
    return {};
}

void NetworkdManager::renew(int ifindex)
{
    linkAction(QStringLiteral("RenewLink"), ifindex);
}

void NetworkdManager::reconfigure(int ifindex)
{
    linkAction(QStringLiteral("ReconfigureLink"), ifindex);
}

void NetworkdManager::linkAction(const QString &method, int ifindex)
{
    QDBusMessage msg = QDBusMessage::createMethodCall(Service, ManagerPath, IfManager, method);
    msg.setArguments({ifindex});
    msg.setInteractiveAuthorizationAllowed(true); // polkit prompt (auth_admin_keep)
    auto *w = new QDBusPendingCallWatcher(bus().asyncCall(msg, 120 * 1000), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [this, w] {
        w->deleteLater();
        const QDBusMessage reply = w->reply();
        if (reply.type() == QDBusMessage::ErrorMessage) {
            const QString name = reply.errorName();
            if (name == QLatin1String("org.freedesktop.DBus.Error.InteractiveAuthorizationRequired")
                || name == QLatin1String("org.freedesktop.DBus.Error.AccessDenied"))
                setError(QStringLiteral("Not authorized to change systemd-networkd links."));
            else
                setError(reply.errorMessage().isEmpty() ? name : reply.errorMessage());
        }
        refresh();
    });
}

void NetworkdManager::setError(const QString &error)
{
    if (m_lastError == error)
        return;
    m_lastError = error;
    Q_EMIT lastErrorChanged();
}

void NetworkdManager::clearError()
{
    setError(QString());
}
