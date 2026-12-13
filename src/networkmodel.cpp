#include "networkmodel.h"

int NetworkModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_items.size();
}

int NetworkModel::strengthPercent(int signal)
{
    // -50 dBm or better is full strength, -100 dBm is nothing.
    const int dbm = signal / 100;
    return qBound(0, 2 * (dbm + 100), 100);
}

QVariant NetworkModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid))
        return {};
    const NetworkItem &n = m_items.at(index.row());
    switch (role) {
    case Qt::DisplayRole:
    case NameRole:
        return n.name;
    case PathRole:
        return n.path;
    case TypeRole:
        return n.type;
    case SecuredRole:
        return n.type != QLatin1String("open");
    case SignalDbmRole:
        return n.signal / 100;
    case StrengthRole:
        return strengthPercent(n.signal);
    case ConnectedRole:
        return n.connected;
    case KnownRole:
        return !n.knownPath.isEmpty();
    case AutoConnectRole:
        return n.autoConnect;
    case LastConnectedRole:
        return n.lastConnected;
    }
    return {};
}

QHash<int, QByteArray> NetworkModel::roleNames() const
{
    return {
        {PathRole, "path"},
        {NameRole, "name"},
        {TypeRole, "securityType"},
        {SecuredRole, "secured"},
        {SignalDbmRole, "signalDbm"},
        {StrengthRole, "strength"},
        {ConnectedRole, "connected"},
        {KnownRole, "known"},
        {AutoConnectRole, "autoConnect"},
        {LastConnectedRole, "lastConnected"},
    };
}

int NetworkModel::indexOf(const QString &path) const
{
    for (int i = 0; i < m_items.size(); ++i) {
        if (m_items.at(i).path == path)
            return i;
    }
    return -1;
}

void NetworkModel::setNetworks(const QList<NetworkItem> &networks)
{
    const int oldCount = m_items.size();

    // 1. drop rows that disappeared
    for (int i = m_items.size() - 1; i >= 0; --i) {
        const QString &path = m_items.at(i).path;
        const bool keep = std::any_of(networks.cbegin(), networks.cend(), [&](const NetworkItem &n) {
            return n.path == path;
        });
        if (!keep) {
            beginRemoveRows({}, i, i);
            m_items.removeAt(i);
            endRemoveRows();
        }
    }

    // 2. walk the new order: update, move or insert
    for (int i = 0; i < networks.size(); ++i) {
        const NetworkItem &n = networks.at(i);
        const int at = indexOf(n.path);
        if (at == i) {
            m_items[i] = n;
            Q_EMIT dataChanged(index(i), index(i));
        } else if (at > i) {
            beginMoveRows({}, at, at, {}, i);
            m_items.move(at, i);
            endMoveRows();
            m_items[i] = n;
            Q_EMIT dataChanged(index(i), index(i));
        } else {
            beginInsertRows({}, i, i);
            m_items.insert(i, n);
            endInsertRows();
        }
    }

    if (oldCount != m_items.size())
        Q_EMIT countChanged();
}
