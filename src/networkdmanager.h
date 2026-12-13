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

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void renew(int ifindex);
    Q_INVOKABLE void reconfigure(int ifindex);
    Q_INVOKABLE QStringList addressesFor(const QString &ifname) const;
    Q_INVOKABLE QVariantMap linkFor(const QString &ifname) const;
    Q_INVOKABLE void clearError();

    // Exposed for tests: parse a Describe() JSON document.
    static QList<LinkItem> parseDescribe(const QByteArray &json, bool includeUnmanaged);
    // A managed, routable physical Ethernet NIC (virtual links have a Kind).
    static bool countsAsWired(const LinkItem &link);

Q_SIGNALS:
    void availableChanged();
    void stateChanged();
    void showUnmanagedChanged();
    void lastErrorChanged();

private Q_SLOTS:
    void onPropertiesChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated);

private:
    void linkAction(const QString &method, int ifindex);
    void setError(const QString &error);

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
};
