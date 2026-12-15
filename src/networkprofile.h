#pragma once
#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVariantMap>

// IP settings for one Wi-Fi network (matched on its SSID) or for wired
// Ethernet, turned into a systemd-networkd .network file (systemd.network(5)).
// Shared by the applet (to read the current file and build the request) and
// the root helper, which validates again and writes the file. Qt Core only.
//
// The defaults take everything the network offers: addresses, DNS servers,
// search domains, NTP servers, routes, MTU, host name, time zone, SIP servers
// and captive-portal URL, over DHCPv4, DHCPv6 and router advertisements.
struct NetworkProfile {
    QString target = QStringLiteral("wifi"); // wifi or wired
    QString ssid; // wifi only

    QString ipv4 = QStringLiteral("dhcp"); // dhcp or manual
    QString address; // manual: 192.0.2.10/24
    QString gateway; // manual, optional
    bool ipv6 = true; // router advertisements and DHCPv6

    // What to take from DHCP and router advertisements.
    bool useDns = true;
    bool useDomains = true;
    bool useNtp = true;
    bool useRoutes = true; // routes and the default gateway
    bool useMtu = true;
    bool useHostname = true;
    bool useTimezone = true;
    bool useSip = true;
    bool useCaptivePortal = true;

    // Added to what the network provides (or used alone when useX is off).
    QStringList dns;
    QStringList domains; // "~corp.example" routes queries without searching
    QStringList ntp;
    int mtu = 0; // 0: the link's default (or the network's, with useMtu)

    static NetworkProfile fromVariantMap(const QVariantMap &map);
    QVariantMap toVariantMap() const;

    // Empty when valid, otherwise a user-facing message.
    QString validate() const;
    // The .network file. Only meaningful when validate() is empty.
    QByteArray toNetworkFile() const;
    // Read a .network file (ours, the shipped defaults or a hand-written one);
    // missing Use…= keys take systemd-networkd's own defaults.
    static NetworkProfile fromNetworkFile(const QByteArray &text, const QString &target, const QString &ssid);

    // File name in /etc/systemd/network for this target. Sorts before the
    // shipped 20-wired.network / 25-wireless.network, so it wins for its links.
    QString fileName() const;
    // The shipped file whose settings apply when there is no file of our own.
    static QString defaultsFileName(const QString &target);
    // SSID= value: networkd takes a whitespace-separated list of globs, so
    // whitespace, glob, quote and control characters become "?" (as does a
    // leading "!", which would invert the match).
    static QString ssidGlob(const QString &ssid);
    // Interface names as the kernel allows them (for "reconfigure").
    static bool validInterfaceName(const QString &name);

    // Values from a free-form field: split on whitespace, commas and semicolons.
    static QStringList splitList(const QString &text);
};
