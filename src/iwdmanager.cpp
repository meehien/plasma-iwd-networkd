#include "iwdmanager.h"

#include "iwdagent.h"
#include "enterpriseprofile.h"

#include <KAuth/Action>
#include <KAuth/ExecuteJob>
#include <QFile>
#include <QSslCertificate>

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QDBusVariant>

namespace
{
const QString Service = QStringLiteral("net.connman.iwd");
const QString IfAdapter = QStringLiteral("net.connman.iwd.Adapter");
const QString IfDevice = QStringLiteral("net.connman.iwd.Device");
const QString IfStation = QStringLiteral("net.connman.iwd.Station");
const QString IfNetwork = QStringLiteral("net.connman.iwd.Network");
const QString IfKnown = QStringLiteral("net.connman.iwd.KnownNetwork");
const QString IfAgentManager = QStringLiteral("net.connman.iwd.AgentManager");
const QString IfProps = QStringLiteral("org.freedesktop.DBus.Properties");
const QString IfObjMgr = QStringLiteral("org.freedesktop.DBus.ObjectManager");
const int ConnectTimeout = 180 * 1000; // Connect() waits for the passphrase prompt and DHCP

QDBusConnection bus()
{
    return QDBusConnection::systemBus();
}
}

IwdManager::IwdManager(QObject *parent)
    : IwdManager(true, parent)
{
}

IwdManager::IwdManager(bool registerAgent, QObject *parent)
    : QObject(parent)
    , m_watcher(new QDBusServiceWatcher(Service, bus(), QDBusServiceWatcher::WatchForOwnerChange, this))
    , m_model(new NetworkModel(this))
    , m_registerAgent(registerAgent)
{
    registerDBusTypes();

    m_refreshTimer.setSingleShot(true);
    m_refreshTimer.setInterval(250);
    connect(&m_refreshTimer, &QTimer::timeout, this, &IwdManager::refreshNetworks);

    m_saveTimeout.setSingleShot(true);
    m_saveTimeout.setInterval(10 * 1000);
    connect(&m_saveTimeout, &QTimer::timeout, this, [this] {
        if (m_connectAfterSave.isEmpty())
            return;
        m_connectAfterSave.clear();
        setError(QStringLiteral("iwd did not pick up the saved profile. Is iwd running and /var/lib/iwd its storage directory?"));
    });

    connect(m_watcher, &QDBusServiceWatcher::serviceRegistered, this, &IwdManager::serviceUp);
    connect(m_watcher, &QDBusServiceWatcher::serviceUnregistered, this, &IwdManager::serviceDown);

    bus().connect(Service, QStringLiteral("/"), IfObjMgr, QStringLiteral("InterfacesAdded"), this,
                  SLOT(onInterfacesAdded(QDBusObjectPath, InterfaceProps)));
    bus().connect(Service, QStringLiteral("/"), IfObjMgr, QStringLiteral("InterfacesRemoved"), this,
                  SLOT(onInterfacesRemoved(QDBusObjectPath, QStringList)));
    // Empty path: every object iwd owns.
    bus().connect(Service, QString(), IfProps, QStringLiteral("PropertiesChanged"), this,
                  SLOT(onPropertiesChanged(QString, QVariantMap, QStringList, QDBusMessage)));

    IwdAgent *agent = IwdAgent::instance();
    connect(agent, &IwdAgent::passphraseRequested, this, &IwdManager::pendingPassphraseChanged);
    connect(agent, &IwdAgent::requestFinished, this, [this](const QString &path, const QString &reason) {
        if (reason == QLatin1String("user-canceled"))
            m_userCanceledPath = path;
        Q_EMIT pendingPassphraseChanged();
    });
    connect(agent, &IwdAgent::released, this, &IwdManager::registerAgent);

    if (bus().interface()->isServiceRegistered(Service))
        serviceUp();
}

void IwdManager::call(const QString &path, const QString &interface, const QString &method, const QVariantList &args,
                      std::function<void(const QDBusMessage &)> onReply, int timeout)
{
    QDBusMessage msg = QDBusMessage::createMethodCall(Service, path, interface, method);
    msg.setArguments(args);
    auto *w = new QDBusPendingCallWatcher(bus().asyncCall(msg, timeout), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [w, onReply = std::move(onReply)] {
        w->deleteLater();
        if (onReply)
            onReply(w->reply());
    });
}

void IwdManager::setProperty(const QString &path, const QString &interface, const QString &name, const QVariant &value)
{
    call(path, IfProps, QStringLiteral("Set"), {interface, name, QVariant::fromValue(QDBusVariant(value))},
         [this](const QDBusMessage &reply) {
             if (reply.type() == QDBusMessage::ErrorMessage)
                 setError(describeError(reply, QString()));
         });
}

void IwdManager::serviceUp()
{
    call(QStringLiteral("/"), IfObjMgr, QStringLiteral("GetManagedObjects"), {}, [this](const QDBusMessage &reply) {
        if (reply.type() == QDBusMessage::ErrorMessage) {
            setError(describeError(reply, QString()));
            return;
        }
        m_objects.clear();
        const auto objects = qdbus_cast<ManagedObjects>(reply.arguments().value(0));
        for (auto it = objects.cbegin(); it != objects.cend(); ++it)
            m_objects.insert(it.key().path(), it.value());
        if (!m_available) {
            m_available = true;
            Q_EMIT availableChanged();
        }
        registerAgent();
        pickDevice();
    });
}

void IwdManager::serviceDown()
{
    m_objects.clear();
    m_ordered.clear();
    m_available = false;
    Q_EMIT availableChanged();
    pickDevice();
}

void IwdManager::registerAgent()
{
    if (!m_registerAgent)
        return;
    call(QStringLiteral("/net/connman/iwd"), IfAgentManager, QStringLiteral("RegisterAgent"),
         {QVariant::fromValue(QDBusObjectPath(IwdAgent::objectPath()))}, [this](const QDBusMessage &reply) {
             // AlreadyExists: another applet instance in this process got there first.
             if (reply.type() == QDBusMessage::ErrorMessage && !reply.errorName().endsWith(QLatin1String("AlreadyExists")))
                 setError(describeError(reply, QString()));
         });
}

void IwdManager::pickDevice()
{
    QString device;
    QString adapter;
    // Prefer a device in station mode; fall back to any device, then any adapter.
    for (auto it = m_objects.cbegin(); it != m_objects.cend(); ++it) {
        if (it->contains(IfStation) && it->contains(IfDevice)) {
            device = it.key();
            break;
        }
        if (device.isEmpty() && it->contains(IfDevice))
            device = it.key();
    }
    if (!device.isEmpty())
        adapter = pathProp(device, IfDevice, QStringLiteral("Adapter"));
    if (adapter.isEmpty()) {
        for (auto it = m_objects.cbegin(); it != m_objects.cend(); ++it) {
            if (it->contains(IfAdapter)) {
                adapter = it.key();
                break;
            }
        }
    }

    if (device != m_devicePath || adapter != m_adapterPath) {
        m_devicePath = device;
        m_adapterPath = adapter;
        Q_EMIT deviceChanged();
    }
    m_wasScanning = scanning();
    Q_EMIT wifiEnabledChanged();
    Q_EMIT scanningChanged();
    refreshNetworks();
}

QString IwdManager::stationPath() const
{
    if (!m_devicePath.isEmpty() && m_objects.value(m_devicePath).contains(IfStation))
        return m_devicePath;
    return {};
}

QVariant IwdManager::prop(const QString &path, const QString &interface, const QString &name) const
{
    return m_objects.value(path).value(interface).value(name);
}

QString IwdManager::pathProp(const QString &path, const QString &interface, const QString &name) const
{
    return prop(path, interface, name).value<QDBusObjectPath>().path();
}

void IwdManager::refreshNetworks()
{
    const QString station = stationPath();
    if (station.isEmpty()) {
        m_ordered.clear();
        rebuildModel();
        return;
    }
    call(station, IfStation, QStringLiteral("GetOrderedNetworks"), {}, [this, station](const QDBusMessage &reply) {
        if (reply.type() == QDBusMessage::ErrorMessage || station != stationPath())
            return;
        QList<QPair<QString, int>> ordered;
        const QDBusArgument arg = reply.arguments().value(0).value<QDBusArgument>();
        arg.beginArray();
        while (!arg.atEnd()) {
            QDBusObjectPath path;
            qint16 signal = 0;
            arg.beginStructure();
            arg >> path >> signal;
            arg.endStructure();
            ordered.append({path.path(), signal});
        }
        arg.endArray();
        m_ordered = ordered;
        rebuildModel();
    });
}

void IwdManager::rebuildModel()
{
    QList<NetworkItem> items;
    for (const auto &[path, signal] : std::as_const(m_ordered)) {
        const QVariantMap net = m_objects.value(path).value(IfNetwork);
        if (net.isEmpty())
            continue;
        NetworkItem n;
        n.path = path;
        n.signal = signal;
        n.name = net.value(QStringLiteral("Name")).toString();
        n.type = net.value(QStringLiteral("Type")).toString();
        n.connected = net.value(QStringLiteral("Connected")).toBool();
        n.knownPath = net.value(QStringLiteral("KnownNetwork")).value<QDBusObjectPath>().path();
        if (!n.knownPath.isEmpty()) {
            const QVariantMap known = m_objects.value(n.knownPath).value(IfKnown);
            n.autoConnect = known.value(QStringLiteral("AutoConnect"), true).toBool();
            n.hidden = known.value(QStringLiteral("Hidden")).toBool();
            n.lastConnected = known.value(QStringLiteral("LastConnectedTime")).toString();
        }
        items.append(n);
    }
    m_model->setNetworks(items);
    Q_EMIT stateChanged();

    if (!m_connectAfterSave.isEmpty()) {
        for (const NetworkItem &n : std::as_const(items)) {
            if (n.path == m_connectAfterSave && !n.knownPath.isEmpty()) {
                const QString path = std::exchange(m_connectAfterSave, QString());
                m_saveTimeout.stop();
                QMetaObject::invokeMethod(this, [this, path] { connectNetwork(path); }, Qt::QueuedConnection);
                break;
            }
        }
    }
}

QString IwdManager::interfaceName() const
{
    return prop(m_devicePath, IfDevice, QStringLiteral("Name")).toString();
}

QString IwdManager::adapterModel() const
{
    const QString model = prop(m_adapterPath, IfAdapter, QStringLiteral("Model")).toString();
    return model.isEmpty() ? prop(m_adapterPath, IfAdapter, QStringLiteral("Name")).toString() : model;
}

bool IwdManager::wifiEnabled() const
{
    if (m_adapterPath.isEmpty() || !prop(m_adapterPath, IfAdapter, QStringLiteral("Powered")).toBool())
        return false;
    return !m_devicePath.isEmpty() && prop(m_devicePath, IfDevice, QStringLiteral("Powered")).toBool();
}

void IwdManager::setWifiEnabled(bool enabled)
{
    if (enabled == wifiEnabled())
        return;
    if (enabled) {
        if (!m_adapterPath.isEmpty() && !prop(m_adapterPath, IfAdapter, QStringLiteral("Powered")).toBool())
            setProperty(m_adapterPath, IfAdapter, QStringLiteral("Powered"), true);
        if (!m_devicePath.isEmpty())
            setProperty(m_devicePath, IfDevice, QStringLiteral("Powered"), true);
    } else if (!m_devicePath.isEmpty()) {
        setProperty(m_devicePath, IfDevice, QStringLiteral("Powered"), false);
    } else if (!m_adapterPath.isEmpty()) {
        setProperty(m_adapterPath, IfAdapter, QStringLiteral("Powered"), false);
    }
}

QString IwdManager::state() const
{
    const QString station = stationPath();
    if (!m_available)
        return QStringLiteral("unavailable");
    if (station.isEmpty())
        return wifiEnabled() ? QStringLiteral("disconnected") : QStringLiteral("off");
    return prop(station, IfStation, QStringLiteral("State")).toString();
}

bool IwdManager::scanning() const
{
    return prop(stationPath(), IfStation, QStringLiteral("Scanning")).toBool();
}

QString IwdManager::connectedName() const
{
    const QString net = pathProp(stationPath(), IfStation, QStringLiteral("ConnectedNetwork"));
    return prop(net, IfNetwork, QStringLiteral("Name")).toString();
}

int IwdManager::connectedStrength() const
{
    const QString net = pathProp(stationPath(), IfStation, QStringLiteral("ConnectedNetwork"));
    for (const auto &[path, signal] : m_ordered) {
        if (path == net)
            return NetworkModel::strengthPercent(signal);
    }
    return 0;
}

bool IwdManager::connectedSecured() const
{
    const QString net = pathProp(stationPath(), IfStation, QStringLiteral("ConnectedNetwork"));
    return prop(net, IfNetwork, QStringLiteral("Type")).toString() != QLatin1String("open");
}

QString IwdManager::pendingPassphrasePath() const
{
    return IwdAgent::instance()->pendingNetwork();
}

QString IwdManager::pendingRequestKind() const
{
    switch (IwdAgent::instance()->pendingKind()) {
    case IwdAgent::Kind::Passphrase:
        return QStringLiteral("passphrase");
    case IwdAgent::Kind::UserAndPassword:
        return QStringLiteral("userpass");
    case IwdAgent::Kind::Password:
        return QStringLiteral("password");
    case IwdAgent::Kind::KeyPassphrase:
        return QStringLiteral("keypass");
    case IwdAgent::Kind::None:
        break;
    }
    return {};
}

QString IwdManager::pendingUser() const
{
    return IwdAgent::instance()->pendingUser();
}

void IwdManager::onInterfacesAdded(const QDBusObjectPath &path, const InterfaceProps &interfaces)
{
    InterfaceProps &obj = m_objects[path.path()];
    for (auto it = interfaces.cbegin(); it != interfaces.cend(); ++it)
        obj.insert(it.key(), it.value());

    if (interfaces.contains(IfDevice) || interfaces.contains(IfStation) || interfaces.contains(IfAdapter))
        pickDevice();
    else if (interfaces.contains(IfNetwork))
        m_refreshTimer.start();
    else if (interfaces.contains(IfKnown))
        rebuildModel();
}

void IwdManager::onInterfacesRemoved(const QDBusObjectPath &path, const QStringList &interfaces)
{
    auto it = m_objects.find(path.path());
    if (it == m_objects.end())
        return;
    for (const QString &i : interfaces)
        it->remove(i);
    if (it->isEmpty())
        m_objects.erase(it);

    if (interfaces.contains(IfDevice) || interfaces.contains(IfStation) || interfaces.contains(IfAdapter))
        pickDevice();
    else if (interfaces.contains(IfNetwork))
        m_refreshTimer.start();
    else if (interfaces.contains(IfKnown))
        rebuildModel();
}

void IwdManager::onPropertiesChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated,
                                     const QDBusMessage &message)
{
    const QString path = message.path();
    if (!m_objects.contains(path))
        return;
    QVariantMap &props = m_objects[path][interface];
    for (auto it = changed.cbegin(); it != changed.cend(); ++it)
        props.insert(it.key(), it.value());
    for (const QString &name : invalidated)
        props.remove(name);

    if (interface == IfAdapter || interface == IfDevice) {
        Q_EMIT wifiEnabledChanged();
        Q_EMIT stateChanged();
        if (interface == IfDevice && changed.contains(QStringLiteral("Mode")))
            pickDevice();
    } else if (interface == IfStation && path == m_devicePath) {
        if (changed.contains(QStringLiteral("Scanning"))) {
            const bool now = scanning();
            if (m_wasScanning && !now)
                refreshNetworks(); // fresh results are in
            m_wasScanning = now;
            Q_EMIT scanningChanged();
        }
        if (changed.contains(QStringLiteral("State")) || changed.contains(QStringLiteral("ConnectedNetwork"))
            || invalidated.contains(QStringLiteral("ConnectedNetwork"))) {
            if (changed.value(QStringLiteral("State")).toString() == QLatin1String("connected"))
                Q_EMIT connected(connectedName());
            refreshNetworks(); // connected network moves to the top
        }
    } else if (interface == IfNetwork || interface == IfKnown) {
        rebuildModel();
    }
}

void IwdManager::setError(const QString &error)
{
    if (m_lastError == error)
        return;
    m_lastError = error;
    Q_EMIT lastErrorChanged();
}

void IwdManager::clearError()
{
    setError(QString());
}

void IwdManager::setBusy(const QString &path)
{
    if (m_busyPath == path)
        return;
    m_busyPath = path;
    Q_EMIT busyChanged();
}

QString IwdManager::describeError(const QDBusMessage &reply, const QString &networkName) const
{
    const QString name = reply.errorName();
    const QString net = networkName.isEmpty() ? QStringLiteral("the network") : QStringLiteral("“%1”").arg(networkName);
    if (name == QLatin1String("org.freedesktop.DBus.Error.AccessDenied"))
        return QStringLiteral("Permission denied by iwd. Your user must be in the “wheel” or “netdev” group.");
    if (name == QLatin1String("org.freedesktop.DBus.Error.NoReply"))
        return QStringLiteral("iwd did not answer in time.");
    if (name == QLatin1String("net.connman.iwd.Failed"))
        return QStringLiteral("Could not connect to %1. Check the passphrase; for a saved network, forget it and try again.").arg(net);
    if (name == QLatin1String("net.connman.iwd.NotConfigured"))
        return QStringLiteral("%1 is an enterprise network: fill in its settings first.").arg(net);
    if (name == QLatin1String("net.connman.iwd.NotSupported"))
        return QStringLiteral("%1 uses a security type iwd does not support (WEP?).").arg(net);
    if (name == QLatin1String("net.connman.iwd.NotFound"))
        return QStringLiteral("%1 was not found.").arg(net);
    if (name == QLatin1String("net.connman.iwd.NotAvailable"))
        return QStringLiteral("The Wi-Fi radio is unavailable (blocked by rfkill / airplane mode?).");
    if (name == QLatin1String("net.connman.iwd.Aborted"))
        return QStringLiteral("Connecting to %1 was aborted.").arg(net);
    const QString msg = reply.errorMessage();
    return msg.isEmpty() ? name : msg;
}

void IwdManager::scan()
{
    const QString station = stationPath();
    if (station.isEmpty())
        return;
    // Busy just means a scan or connection is already running.
    call(station, IfStation, QStringLiteral("Scan"), {}, nullptr);
}

void IwdManager::connectNetwork(const QString &networkPath)
{
    const QString name = prop(networkPath, IfNetwork, QStringLiteral("Name")).toString();
    clearError();
    m_userCanceledPath.clear();
    setBusy(networkPath);
    call(networkPath, IfNetwork, QStringLiteral("Connect"), {}, [this, networkPath, name](const QDBusMessage &reply) {
        if (m_busyPath == networkPath)
            setBusy(QString());
        if (reply.type() != QDBusMessage::ErrorMessage)
            return;
        const bool userCanceled = m_userCanceledPath == networkPath;
        m_userCanceledPath.clear();
        if (userCanceled)
            return;
        setError(describeError(reply, name));
    }, ConnectTimeout);
}

void IwdManager::connectHidden(const QString &ssid)
{
    const QString station = stationPath();
    if (station.isEmpty() || ssid.isEmpty())
        return;
    clearError();
    setBusy(QStringLiteral("hidden:") + ssid);
    call(station, IfStation, QStringLiteral("ConnectHiddenNetwork"), {ssid}, [this, ssid](const QDBusMessage &reply) {
        setBusy(QString());
        if (reply.type() == QDBusMessage::ErrorMessage && !m_userCanceledPath.isEmpty()) {
            m_userCanceledPath.clear();
            return;
        }
        if (reply.type() == QDBusMessage::ErrorMessage)
            setError(describeError(reply, ssid));
    }, ConnectTimeout);
}

void IwdManager::disconnectNetwork()
{
    const QString station = stationPath();
    if (station.isEmpty())
        return;
    call(station, IfStation, QStringLiteral("Disconnect"), {}, [this](const QDBusMessage &reply) {
        if (reply.type() == QDBusMessage::ErrorMessage)
            setError(describeError(reply, QString()));
    });
}

void IwdManager::forget(const QString &networkPath)
{
    const QString known = pathProp(networkPath, IfNetwork, QStringLiteral("KnownNetwork"));
    if (known.isEmpty())
        return;
    call(known, IfKnown, QStringLiteral("Forget"), {}, [this](const QDBusMessage &reply) {
        if (reply.type() == QDBusMessage::ErrorMessage)
            setError(describeError(reply, QString()));
    });
}

void IwdManager::setAutoConnect(const QString &networkPath, bool enabled)
{
    const QString known = pathProp(networkPath, IfNetwork, QStringLiteral("KnownNetwork"));
    if (!known.isEmpty())
        setProperty(known, IfKnown, QStringLiteral("AutoConnect"), enabled);
}

void IwdManager::providePassphrase(const QString &passphrase)
{
    IwdAgent::instance()->reply(passphrase);
}

void IwdManager::cancelPassphrase()
{
    IwdAgent::instance()->cancel();
}

void IwdManager::provideCredentials(const QString &user, const QString &secret)
{
    IwdAgent::instance()->reply(secret, user);
}

QStringList IwdManager::phase2Methods(const QString &method) const
{
    return EnterpriseProfile::phase2Methods(method);
}

bool IwdManager::hasSystemCaBundle() const
{
    return !EnterpriseProfile::systemCaBundle().isEmpty();
}

QVariantMap IwdManager::readCertificate(const QUrl &url) const
{
    QFile f(url.isLocalFile() ? url.toLocalFile() : url.toString());
    if (f.size() > 512 * 1024)
        return {{QStringLiteral("error"), QStringLiteral("The file is too large for a CA certificate.")}};
    if (!f.open(QIODevice::ReadOnly))
        return {{QStringLiteral("error"), QStringLiteral("Cannot read %1: %2").arg(f.fileName(), f.errorString())}};
    const QByteArray data = f.readAll();
    QList<QSslCertificate> certs = QSslCertificate::fromData(data, QSsl::Pem);
    if (certs.isEmpty())
        certs = QSslCertificate::fromData(data, QSsl::Der); // eduroam CAs are often shipped as DER .crt/.cer
    if (certs.isEmpty())
        return {{QStringLiteral("error"), QStringLiteral("%1 is not a PEM or DER certificate.").arg(f.fileName())}};
    QByteArray pem;
    QStringList names;
    for (const QSslCertificate &c : std::as_const(certs)) {
        pem += c.toPem();
        const QStringList cn = c.subjectInfo(QSslCertificate::CommonName);
        names << (cn.isEmpty() ? c.subjectDisplayName() : cn.join(QStringLiteral(", ")));
    }
    return {{QStringLiteral("pem"), QString::fromLatin1(pem)}, {QStringLiteral("summary"), names.join(QStringLiteral("; "))}};
}

QString IwdManager::validateEnterprise(const QString &networkPath, const QVariantMap &settings) const
{
    EnterpriseProfile p = EnterpriseProfile::fromVariantMap(settings);
    p.ssid = prop(networkPath, IfNetwork, QStringLiteral("Name")).toString();
    return p.validate();
}

void IwdManager::saveEnterprise(const QString &networkPath, const QVariantMap &settings)
{
    EnterpriseProfile p = EnterpriseProfile::fromVariantMap(settings);
    p.ssid = prop(networkPath, IfNetwork, QStringLiteral("Name")).toString();
    if (const QString err = p.validate(); !err.isEmpty()) {
        setError(err);
        return;
    }
    clearError();
    m_provisioningPath = networkPath;
    Q_EMIT provisioningChanged();

    KAuth::Action action(QStringLiteral("org.iwdnetworkd.provision.write"));
    action.setHelperId(QStringLiteral("org.iwdnetworkd.provision"));
    action.setArguments(p.toVariantMap());
    action.setTimeout(120 * 1000); // includes the time spent in the password dialog
    KAuth::ExecuteJob *job = action.execute();
    connect(job, &KJob::result, this, [this, job, networkPath] {
        m_provisioningPath.clear();
        Q_EMIT provisioningChanged();
        if (job->error() == KAuth::ActionReply::UserCancelledError)
            return;
        if (job->error() == KAuth::ActionReply::AuthorizationDeniedError) {
            setError(QStringLiteral("Not authorized to save enterprise Wi-Fi settings."));
            return;
        }
        if (job->error()) {
            setError(job->errorText().isEmpty() ? job->errorString() : job->errorText());
            return;
        }
        // A new profile shows up as a KnownNetwork once iwd's directory watch
        // fires; an edited one is already known.
        if (!pathProp(networkPath, IfNetwork, QStringLiteral("KnownNetwork")).isEmpty()) {
            connectNetwork(networkPath);
        } else {
            m_connectAfterSave = networkPath;
            m_saveTimeout.start();
        }
    });
    job->start();
}
