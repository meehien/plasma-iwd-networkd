#pragma once
#include <QDBusContext>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QObject>

// net.connman.iwd.Agent. One instance per process: iwd picks the agent whose
// bus name matches the caller of Network.Connect, and every applet in
// plasmashell shares the same system-bus connection.
class IwdAgent : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "net.connman.iwd.Agent")

public:
    // What iwd is waiting for.
    enum class Kind {
        None,
        Passphrase, // PSK passphrase
        UserAndPassword, // 802.1X user name + password
        Password, // 802.1X password for a known user
        KeyPassphrase, // 802.1X client key passphrase
    };

    static IwdAgent *instance();
    static QString objectPath();

    bool hasPendingRequest() const { return !m_pendingNetwork.isEmpty(); }
    QString pendingNetwork() const { return m_pendingNetwork; }
    Kind pendingKind() const { return m_kind; }
    QString pendingUser() const { return m_user; }

    // Answer the pending request: the secret, plus the user name for UserAndPassword.
    void reply(const QString &secret, const QString &user = {});
    void cancel();

public Q_SLOTS:
    Q_SCRIPTABLE QString RequestPassphrase(const QDBusObjectPath &network);
    Q_SCRIPTABLE QString RequestPrivateKeyPassphrase(const QDBusObjectPath &network);
    Q_SCRIPTABLE QString RequestUserNameAndPassword(const QDBusObjectPath &network, QString &password);
    Q_SCRIPTABLE QString RequestUserPassword(const QDBusObjectPath &network, const QString &user);
    Q_SCRIPTABLE Q_NOREPLY void Cancel(const QString &reason);
    Q_SCRIPTABLE Q_NOREPLY void Release();

Q_SIGNALS:
    void passphraseRequested(const QString &networkPath);
    void requestFinished(const QString &networkPath, const QString &reason);
    void released();

private:
    explicit IwdAgent(QObject *parent = nullptr);
    void begin(const QDBusObjectPath &network, Kind kind, const QString &user = {});
    void clear();

    QDBusMessage m_pendingMessage;
    QString m_pendingNetwork;
    Kind m_kind = Kind::None;
    QString m_user;
};
