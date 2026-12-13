#include "iwdagent.h"

#include <QCoreApplication>
#include <QDBusConnection>

static const QString s_canceled = QStringLiteral("net.connman.iwd.Agent.Error.Canceled");

IwdAgent::IwdAgent(QObject *parent)
    : QObject(parent)
{
    QDBusConnection::systemBus().registerObject(objectPath(), this, QDBusConnection::ExportScriptableSlots);
}

IwdAgent *IwdAgent::instance()
{
    static IwdAgent *agent = new IwdAgent(QCoreApplication::instance());
    return agent;
}

QString IwdAgent::objectPath()
{
    return QStringLiteral("/org/iwdnetworkd/agent");
}

void IwdAgent::begin(const QDBusObjectPath &network, Kind kind, const QString &user)
{
    // A new request supersedes one the user never answered.
    if (hasPendingRequest())
        cancel();
    setDelayedReply(true);
    m_pendingMessage = message();
    m_pendingNetwork = network.path();
    m_kind = kind;
    m_user = user;
    Q_EMIT passphraseRequested(m_pendingNetwork);
}

void IwdAgent::clear()
{
    m_pendingMessage = {};
    m_pendingNetwork.clear();
    m_kind = Kind::None;
    m_user.clear();
}

QString IwdAgent::RequestPassphrase(const QDBusObjectPath &network)
{
    begin(network, Kind::Passphrase);
    return {};
}

QString IwdAgent::RequestPrivateKeyPassphrase(const QDBusObjectPath &network)
{
    begin(network, Kind::KeyPassphrase);
    return {};
}

// D-Bus signature (s, s): QtDBus maps the second out-argument to the reference parameter.
QString IwdAgent::RequestUserNameAndPassword(const QDBusObjectPath &network, QString &password)
{
    Q_UNUSED(password);
    begin(network, Kind::UserAndPassword);
    return {};
}

QString IwdAgent::RequestUserPassword(const QDBusObjectPath &network, const QString &user)
{
    begin(network, Kind::Password, user);
    return {};
}

void IwdAgent::reply(const QString &secret, const QString &user)
{
    if (!hasPendingRequest())
        return;
    QDBusMessage r = m_kind == Kind::UserAndPassword ? m_pendingMessage.createReply(QVariantList{user, secret})
                                                              : m_pendingMessage.createReply(secret);
    QDBusConnection::systemBus().send(r);
    const QString path = m_pendingNetwork;
    clear();
    Q_EMIT requestFinished(path, QString());
}

void IwdAgent::cancel()
{
    if (!hasPendingRequest())
        return;
    QDBusConnection::systemBus().send(m_pendingMessage.createErrorReply(s_canceled, QStringLiteral("Canceled by user")));
    const QString path = m_pendingNetwork;
    clear();
    Q_EMIT requestFinished(path, QStringLiteral("user-canceled"));
}

void IwdAgent::Cancel(const QString &reason)
{
    // iwd gave up on the request (timeout, out of range, ...): no reply expected.
    const QString path = m_pendingNetwork;
    clear();
    Q_EMIT requestFinished(path, reason);
}

void IwdAgent::Release()
{
    Cancel(QStringLiteral("shutdown"));
    Q_EMIT released();
}
