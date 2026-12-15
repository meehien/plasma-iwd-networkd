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
#include <QDir>
#include <QFile>

#include <KAuth/Action>
#include <KAuth/ExecuteJob>

#include "networkprofile.h"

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
        for (const QJsonValue &d : o.value(QStringLiteral("SearchDomains")).toArray()) {
            const QString s = d.toObject().value(QStringLiteral("Domain")).toString();
            if (!s.isEmpty() && !l.domains.contains(s))
                l.domains << s;
        }
        for (const QJsonValue &d : o.value(QStringLiteral("RouteDomains")).toArray()) {
            const QString s = d.toObject().value(QStringLiteral("Domain")).toString();
            if (!s.isEmpty() && !l.domains.contains(QLatin1Char('~') + s))
                l.domains << QLatin1Char('~') + s;
        }
        // NTP servers are names ("Server") or addresses.
        for (const QJsonValue &n : o.value(QStringLiteral("NTP")).toArray()) {
            const QJsonObject no = n.toObject();
            QString s = no.value(QStringLiteral("Server")).toString();
            if (s.isEmpty())
                s = addressString(no, QStringLiteral("Address"));
            if (!s.isEmpty() && !l.ntp.contains(s))
                l.ntp << s;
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
                {QStringLiteral("domains"), l.domains},
                {QStringLiteral("ntp"), l.ntp},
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

QString NetworkdManager::networkDir()
{
    const QString dir = qEnvironmentVariable("IWDNETWORKD_NETWORK_DIR");
    return dir.isEmpty() ? QStringLiteral("/etc/systemd/network") : dir;
}

QVariantMap NetworkdManager::ipSettings(const QString &target, const QString &ssid) const
{
    NetworkProfile wanted;
    wanted.target = target;
    wanted.ssid = ssid;
    // The applet's own file, else the shipped defaults (all world-readable).
    const QDir dir(networkDir());
    const QString own = dir.filePath(wanted.fileName());
    const QString fallback = dir.filePath(NetworkProfile::defaultsFileName(target));
    const bool custom = QFile::exists(own);
    QFile f(custom ? own : fallback);
    NetworkProfile p = wanted;
    if (f.open(QIODevice::ReadOnly))
        p = NetworkProfile::fromNetworkFile(f.readAll(), target, ssid);
    QVariantMap m = p.toVariantMap();
    m.insert(QStringLiteral("custom"), custom);
    m.insert(QStringLiteral("file"), f.exists() ? f.fileName() : QString());
    m.insert(QStringLiteral("ownFile"), own);
    return m;
}

QString NetworkdManager::validateIpSettings(const QVariantMap &settings) const
{
    return NetworkProfile::fromVariantMap(settings).validate();
}

void NetworkdManager::saveIpSettings(const QVariantMap &settings, const QString &ifname)
{
    const NetworkProfile p = NetworkProfile::fromVariantMap(settings);
    if (const QString err = p.validate(); !err.isEmpty()) {
        setError(err);
        Q_EMIT ipSettingsDone(false);
        return;
    }
    QVariantMap args = p.toVariantMap();
    args.insert(QStringLiteral("ifname"), ifname);
    runHelper(QStringLiteral("writenetwork"), args);
}

void NetworkdManager::resetIpSettings(const QString &target, const QString &ssid, const QString &ifname)
{
    runHelper(QStringLiteral("resetnetwork"),
              {{QStringLiteral("target"), target}, {QStringLiteral("ssid"), ssid}, {QStringLiteral("ifname"), ifname}});
}

void NetworkdManager::runHelper(const QString &name, const QVariantMap &args)
{
    if (m_savingSettings)
        return;
    clearError();
    m_savingSettings = true;
    Q_EMIT savingSettingsChanged();

    KAuth::Action action(QStringLiteral("org.iwdnetworkd.provision.") + name);
    action.setHelperId(QStringLiteral("org.iwdnetworkd.provision"));
    action.setArguments(args);
    action.setTimeout(120 * 1000); // includes the time spent in the password dialog
    KAuth::ExecuteJob *job = action.execute();
    connect(job, &KJob::result, this, [this, job] {
        m_savingSettings = false;
        Q_EMIT savingSettingsChanged();
        bool ok = false;
        if (job->error() == KAuth::ActionReply::UserCancelledError) {
            // nothing to report
        } else if (job->error() == KAuth::ActionReply::AuthorizationDeniedError) {
            setError(QStringLiteral("Not authorized to change IP settings."));
        } else if (job->error()) {
            setError(job->errorText().isEmpty() ? job->errorString() : job->errorText());
        } else {
            ok = true;
            const QString warning = job->data().value(QStringLiteral("warning")).toString();
            if (!warning.isEmpty())
                setError(warning);
        }
        Q_EMIT ipSettingsDone(ok);
        refresh();
    });
    job->start();
}
