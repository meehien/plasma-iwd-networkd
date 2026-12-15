#include "linkmodel.h"

int LinkModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_items.size();
}

QVariant LinkModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid))
        return {};
    const LinkItem &l = m_items.at(index.row());
    switch (role) {
    case Qt::DisplayRole:
    case NameRole:
        return l.name;
    case IndexRole:
        return l.index;
    case TypeRole:
        return l.type;
    case KindRole:
        return l.kind;
    case AdminStateRole:
        return l.adminState;
    case OperStateRole:
        return l.operState;
    case OnlineStateRole:
        return l.onlineState;
    case AddressesRole:
        return l.addresses;
    case GatewaysRole:
        return l.gateways;
    case DnsRole:
        return l.dns;
    case NetworkFileRole:
        return l.networkFile;
    case SsidRole:
        return l.ssid;
    case HwAddressRole:
        return l.hwAddress;
    case WirelessRole:
        return l.type == QLatin1String("wlan");
    case DomainsRole:
        return l.domains;
    case NtpRole:
        return l.ntp;
    }
    return {};
}

QHash<int, QByteArray> LinkModel::roleNames() const
{
    return {
        {IndexRole, "ifindex"},
        {NameRole, "name"},
        {TypeRole, "linkType"},
        {KindRole, "kind"},
        {AdminStateRole, "adminState"},
        {OperStateRole, "operState"},
        {OnlineStateRole, "onlineState"},
        {AddressesRole, "addresses"},
        {GatewaysRole, "gateways"},
        {DnsRole, "dns"},
        {NetworkFileRole, "networkFile"},
        {SsidRole, "ssid"},
        {HwAddressRole, "hwAddress"},
        {WirelessRole, "wireless"},
        {DomainsRole, "domains"},
        {NtpRole, "ntp"},
    };
}

int LinkModel::find(int ifindex) const
{
    for (int i = 0; i < m_items.size(); ++i) {
        if (m_items.at(i).index == ifindex)
            return i;
    }
    return -1;
}

void LinkModel::setLinks(const QList<LinkItem> &links)
{
    const int oldCount = m_items.size();
    for (int i = m_items.size() - 1; i >= 0; --i) {
        const int idx = m_items.at(i).index;
        if (std::none_of(links.cbegin(), links.cend(), [idx](const LinkItem &l) { return l.index == idx; })) {
            beginRemoveRows({}, i, i);
            m_items.removeAt(i);
            endRemoveRows();
        }
    }
    for (int i = 0; i < links.size(); ++i) {
        const LinkItem &l = links.at(i);
        const int at = find(l.index);
        if (at == i) {
            if (!(m_items.at(i) == l)) {
                m_items[i] = l;
                Q_EMIT dataChanged(index(i), index(i));
            }
        } else if (at > i) {
            beginMoveRows({}, at, at, {}, i);
            m_items.move(at, i);
            endMoveRows();
            m_items[i] = l;
            Q_EMIT dataChanged(index(i), index(i));
        } else {
            beginInsertRows({}, i, i);
            m_items.insert(i, l);
            endInsertRows();
        }
    }
    if (oldCount != m_items.size())
        Q_EMIT countChanged();
}
