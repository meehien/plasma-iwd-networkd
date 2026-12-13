#include "nmcompattypes.h"
#include "nmcompatstate.h"

NetworkStatus::NetworkStatus(QObject *parent)
    : QObject(parent)
{
    auto *s = NmCompatState::instance();
    connect(s, &NmCompatState::activeConnectionsChanged, this, [this, s] { Q_EMIT activeConnectionsChanged(s->activeConnections()); });
    connect(s, &NmCompatState::connectivityChanged, this, [this, s] { Q_EMIT connectivityChanged(s->connectivity()); });
}

QString NetworkStatus::activeConnections() const
{
    return NmCompatState::instance()->activeConnections();
}

QUrl NetworkStatus::networkCheckUrl() const
{
    return NmCompatState::instance()->checkUrl();
}

int NetworkStatus::connectivity() const
{
    return NmCompatState::instance()->connectivity();
}

QString NetworkStatus::checkUnknownReason() const
{
    return NmCompatState::instance()->unknownReason();
}

ConnectionIcon::ConnectionIcon(QObject *parent)
    : QObject(parent)
{
    auto *s = NmCompatState::instance();
    connect(s, &NmCompatState::connectingChanged, this, [this, s] { Q_EMIT connectingChanged(s->connecting()); });
    connect(s, &NmCompatState::iconChanged, this, [this] {
        Q_EMIT connectionIconChanged(connectionIcon());
        Q_EMIT connectionTooltipIconChanged(connectionTooltipIcon());
    });
}

bool ConnectionIcon::connecting() const
{
    return NmCompatState::instance()->connecting();
}

QString ConnectionIcon::connectionIcon() const
{
    const QString icon = NmCompatState::instance()->icon();
    const bool limited = m_connectivity == NmCompatState::Portal || m_connectivity == NmCompatState::Limited;
    if (limited && !icon.contains(QLatin1String("available")))
        return icon + QStringLiteral("-limited");
    return icon;
}

QString ConnectionIcon::connectionTooltipIcon() const
{
    return NmCompatState::instance()->tooltipIcon();
}

void ConnectionIcon::setConnectivity(int connectivity)
{
    if (m_connectivity == connectivity)
        return;
    const QString before = connectionIcon();
    m_connectivity = connectivity;
    Q_EMIT connectivityChanged(connectivity);
    if (connectionIcon() != before)
        Q_EMIT connectionIconChanged(connectionIcon());
}
