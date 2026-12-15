#pragma once
#include <QAbstractListModel>
#include <QStringList>

struct LinkItem {
    int index = 0;
    QString name;
    QString type; // ether, wlan, loopback, none (wireguard), ...
    QString kind; // veth, bridge, wireguard, dummy, ... (empty for physical NICs)
    QString adminState; // configured, configuring, unmanaged, failed, linger, pending, initialized
    QString operState; // off, no-carrier, dormant, degraded-carrier, carrier, degraded, enslaved, routable
    QString onlineState;
    QStringList addresses; // "192.0.2.10/24 (DHCPv4)"
    QStringList gateways;
    QStringList dns;
    QStringList domains; // search and routing domains in use
    QStringList ntp; // NTP servers networkd hands to timesyncd
    QString networkFile;
    QString ssid;
    QString hwAddress;
    bool operator==(const LinkItem &) const = default;
};

class LinkModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Roles {
        IndexRole = Qt::UserRole + 1,
        NameRole,
        TypeRole,
        KindRole,
        AdminStateRole,
        OperStateRole,
        OnlineStateRole,
        AddressesRole,
        GatewaysRole,
        DnsRole,
        NetworkFileRole,
        SsidRole,
        HwAddressRole,
        WirelessRole,
        DomainsRole,
        NtpRole,
    };
    Q_ENUM(Roles)

    using QAbstractListModel::QAbstractListModel;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void setLinks(const QList<LinkItem> &links);
    const QList<LinkItem> &links() const { return m_items; }

Q_SIGNALS:
    void countChanged();

private:
    int find(int ifindex) const;
    QList<LinkItem> m_items;
};
