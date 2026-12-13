#pragma once
#include <QAbstractListModel>

struct NetworkItem {
    QString path;
    QString name;
    QString type; // open, wep, psk, 8021x
    int signal = -10000; // 100 * dBm
    bool connected = false;
    QString knownPath;
    bool autoConnect = true;
    bool hidden = false;
    QString lastConnected;
};

class NetworkModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Roles {
        PathRole = Qt::UserRole + 1,
        NameRole,
        TypeRole,
        SecuredRole,
        SignalDbmRole,
        StrengthRole,
        ConnectedRole,
        KnownRole,
        AutoConnectRole,
        LastConnectedRole,
    };
    Q_ENUM(Roles)

    using QAbstractListModel::QAbstractListModel;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    // Replace the contents while keeping rows that still exist, so views keep
    // their delegates (and the expanded/password state) across refreshes.
    void setNetworks(const QList<NetworkItem> &networks);
    const QList<NetworkItem> &networks() const { return m_items; }
    int indexOf(const QString &path) const;

    static int strengthPercent(int signal100dBm);

Q_SIGNALS:
    void countChanged();

private:
    QList<NetworkItem> m_items;
};
