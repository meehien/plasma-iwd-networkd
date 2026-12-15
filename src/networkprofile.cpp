#include "networkprofile.h"

#include <QCryptographicHash>
#include <QHostAddress>
#include <QRegularExpression>

namespace
{
const QString Wifi = QStringLiteral("wifi");
const QString Wired = QStringLiteral("wired");

QString yesNo(bool b)
{
    return b ? QStringLiteral("yes") : QStringLiteral("no");
}

bool validHostName(const QString &s)
{
    static const QRegularExpression re(QStringLiteral(R"(^(?=.{1,253}\.?$)([A-Za-z0-9]([A-Za-z0-9-]{0,61}[A-Za-z0-9])?\.)*[A-Za-z0-9]([A-Za-z0-9-]{0,61}[A-Za-z0-9])?\.?$)"));
    return re.match(s).hasMatch();
}

bool validDomain(const QString &s)
{
    // "~." routes every query to this link's DNS servers.
    if (s == QLatin1String("~."))
        return true;
    return validHostName(s.startsWith(QLatin1Char('~')) ? s.mid(1) : s);
}

bool validIp(const QString &s)
{
    QHostAddress a;
    return a.setAddress(s) && !s.contains(QLatin1Char('/'));
}

// A minimal reader for the keys this profile uses: section → key → values.
using Ini = QMap<QString, QMultiMap<QString, QString>>;

Ini parse(const QByteArray &text)
{
    Ini ini;
    QString section;
    for (const QByteArray &raw : text.split('\n')) {
        const QString line = QString::fromUtf8(raw).trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')) || line.startsWith(QLatin1Char(';')))
            continue;
        if (line.startsWith(QLatin1Char('[')) && line.endsWith(QLatin1Char(']'))) {
            section = line.mid(1, line.size() - 2).trimmed();
            continue;
        }
        const qsizetype eq = line.indexOf(QLatin1Char('='));
        if (eq <= 0)
            continue;
        ini[section].insert(line.left(eq).trimmed(), line.mid(eq + 1).trimmed());
    }
    return ini;
}

// Last value of a key (later assignments win in systemd), or "" if absent.
QString last(const Ini &ini, const QString &section, const QString &key)
{
    const auto values = ini.value(section).values(key); // most recent first
    return values.isEmpty() ? QString() : values.first();
}

bool boolOr(const Ini &ini, const QString &section, const QString &key, bool fallback)
{
    const QString v = last(ini, section, key).toLower();
    if (v.isEmpty())
        return fallback;
    return v == QLatin1String("yes") || v == QLatin1String("true") || v == QLatin1String("1") || v == QLatin1String("on");
}

// List keys (DNS=, Domains=, NTP=) accumulate; an empty assignment resets.
QStringList list(const Ini &ini, const QString &section, const QString &key)
{
    QStringList out;
    auto values = ini.value(section).values(key);
    std::reverse(values.begin(), values.end()); // file order
    for (const QString &v : values) {
        if (v.isEmpty())
            out.clear();
        else
            out += v.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    }
    return out;
}
} // namespace

NetworkProfile NetworkProfile::fromVariantMap(const QVariantMap &m)
{
    NetworkProfile p;
    p.target = m.value(QStringLiteral("target"), p.target).toString();
    p.ssid = m.value(QStringLiteral("ssid")).toString();
    p.ipv4 = m.value(QStringLiteral("ipv4"), p.ipv4).toString();
    p.address = m.value(QStringLiteral("address")).toString().trimmed();
    p.gateway = m.value(QStringLiteral("gateway")).toString().trimmed();
    p.ipv6 = m.value(QStringLiteral("ipv6"), p.ipv6).toBool();
    p.useDns = m.value(QStringLiteral("useDns"), p.useDns).toBool();
    p.useDomains = m.value(QStringLiteral("useDomains"), p.useDomains).toBool();
    p.useNtp = m.value(QStringLiteral("useNtp"), p.useNtp).toBool();
    p.useRoutes = m.value(QStringLiteral("useRoutes"), p.useRoutes).toBool();
    p.useMtu = m.value(QStringLiteral("useMtu"), p.useMtu).toBool();
    p.useHostname = m.value(QStringLiteral("useHostname"), p.useHostname).toBool();
    p.useTimezone = m.value(QStringLiteral("useTimezone"), p.useTimezone).toBool();
    p.useSip = m.value(QStringLiteral("useSip"), p.useSip).toBool();
    p.useCaptivePortal = m.value(QStringLiteral("useCaptivePortal"), p.useCaptivePortal).toBool();
    // Lists arrive as lists (from C++) or as typed text (from the form).
    auto lst = [&m](const char *key) {
        const QVariant v = m.value(QLatin1String(key));
        return v.typeId() == QMetaType::QString ? splitList(v.toString()) : v.toStringList();
    };
    p.dns = lst("dns");
    p.domains = lst("domains");
    p.ntp = lst("ntp");
    p.mtu = m.value(QStringLiteral("mtu"), 0).toInt();
    return p;
}

QVariantMap NetworkProfile::toVariantMap() const
{
    return {
        {QStringLiteral("target"), target},
        {QStringLiteral("ssid"), ssid},
        {QStringLiteral("ipv4"), ipv4},
        {QStringLiteral("address"), address},
        {QStringLiteral("gateway"), gateway},
        {QStringLiteral("ipv6"), ipv6},
        {QStringLiteral("useDns"), useDns},
        {QStringLiteral("useDomains"), useDomains},
        {QStringLiteral("useNtp"), useNtp},
        {QStringLiteral("useRoutes"), useRoutes},
        {QStringLiteral("useMtu"), useMtu},
        {QStringLiteral("useHostname"), useHostname},
        {QStringLiteral("useTimezone"), useTimezone},
        {QStringLiteral("useSip"), useSip},
        {QStringLiteral("useCaptivePortal"), useCaptivePortal},
        {QStringLiteral("dns"), dns},
        {QStringLiteral("domains"), domains},
        {QStringLiteral("ntp"), ntp},
        {QStringLiteral("mtu"), mtu},
    };
}

QStringList NetworkProfile::splitList(const QString &text)
{
    return text.split(QRegularExpression(QStringLiteral("[\\s,;]+")), Qt::SkipEmptyParts);
}

QString NetworkProfile::validate() const
{
    if (target != Wifi && target != Wired)
        return QStringLiteral("Unknown connection type.");
    if (target == Wifi) {
        const QByteArray bytes = ssid.toUtf8();
        if (bytes.isEmpty() || bytes.size() > 32)
            return QStringLiteral("The network name must be 1 to 32 bytes.");
    }
    if (ipv4 != QLatin1String("dhcp") && ipv4 != QLatin1String("manual"))
        return QStringLiteral("Choose automatic (DHCP) or manual IPv4.");
    if (ipv4 == QLatin1String("manual")) {
        const auto subnet = QHostAddress::parseSubnet(address);
        const qsizetype slash = address.indexOf(QLatin1Char('/'));
        if (slash < 0 || subnet.first.protocol() != QAbstractSocket::IPv4Protocol || subnet.second < 1 || subnet.second > 32
            || !validIp(address.left(slash)))
            return QStringLiteral("Enter the address with its prefix, like 192.168.1.20/24.");
        if (!gateway.isEmpty()) {
            QHostAddress gw;
            if (!gw.setAddress(gateway) || gw.protocol() != QAbstractSocket::IPv4Protocol)
                return QStringLiteral("The gateway must be an IPv4 address, like 192.168.1.1.");
        }
    }
    if (dns.size() > 8)
        return QStringLiteral("At most 8 DNS servers.");
    for (const QString &d : dns) {
        if (!validIp(d))
            return QStringLiteral("“%1” is not an IP address (DNS servers).").arg(d);
    }
    if (domains.size() > 16)
        return QStringLiteral("At most 16 search domains.");
    for (const QString &d : domains) {
        if (!validDomain(d))
            return QStringLiteral("“%1” is not a domain name (search domains).").arg(d);
    }
    if (ntp.size() > 8)
        return QStringLiteral("At most 8 NTP servers.");
    for (const QString &n : ntp) {
        if (!validIp(n) && !validHostName(n))
            return QStringLiteral("“%1” is not a host name or address (NTP servers).").arg(n);
    }
    if (mtu != 0 && (mtu < 576 || mtu > 9216))
        return QStringLiteral("The MTU must be between 576 and 9216, or empty.");
    if (mtu != 0 && mtu < 1280 && ipv6)
        return QStringLiteral("IPv6 needs an MTU of at least 1280.");
    return {};
}

QString NetworkProfile::ssidGlob(const QString &ssid)
{
    QString out;
    for (const QChar c : ssid) {
        const bool special = c.isSpace() || c.category() == QChar::Other_Control || c == QLatin1Char('*') || c == QLatin1Char('?')
            || c == QLatin1Char('[') || c == QLatin1Char(']') || c == QLatin1Char('\\') || c == QLatin1Char('"') || c == QLatin1Char('\'');
        out += special ? QLatin1Char('?') : c;
    }
    if (out.startsWith(QLatin1Char('!')))
        out[0] = QLatin1Char('?');
    return out;
}

QString NetworkProfile::fileName() const
{
    if (target == Wired)
        return QStringLiteral("19-wired.network");
    // Readable when the SSID allows it; a hash keeps "my net" and "my_net" apart.
    QString safe;
    bool plain = true;
    for (const QChar c : ssid) {
        const bool ok = (c >= QLatin1Char('a') && c <= QLatin1Char('z')) || (c >= QLatin1Char('A') && c <= QLatin1Char('Z'))
            || (c >= QLatin1Char('0') && c <= QLatin1Char('9')) || c == QLatin1Char('-') || c == QLatin1Char('_');
        safe += ok ? c : QLatin1Char('_');
        plain = plain && ok;
    }
    if (!plain)
        safe += QLatin1Char('-') + QString::fromLatin1(QCryptographicHash::hash(ssid.toUtf8(), QCryptographicHash::Sha256).toHex().left(8));
    return QStringLiteral("24-wireless-%1.network").arg(safe);
}

QString NetworkProfile::defaultsFileName(const QString &target)
{
    return target == Wired ? QStringLiteral("20-wired.network") : QStringLiteral("25-wireless.network");
}

bool NetworkProfile::validInterfaceName(const QString &name)
{
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9_.-]{1,15}$"));
    return re.match(name).hasMatch() && name != QLatin1String(".") && name != QLatin1String("..");
}

QByteArray NetworkProfile::toNetworkFile() const
{
    const bool wifi = target == Wifi;
    const bool dhcp4 = ipv4 == QLatin1String("dhcp");
    const int metric = wifi ? 600 : 100;
    QStringList o;
    auto add = [&o](const QString &line) { o << line; };

    add(QStringLiteral("# Written by the iwd-networkd applet (IP settings for %1).").arg(wifi ? QStringLiteral("one Wi-Fi network") : QStringLiteral("wired Ethernet")));
    add(QStringLiteral("# Change it in the applet; \"Reset to defaults\" removes this file."));
    add(QStringLiteral("[Match]"));
    if (wifi) {
        add(QStringLiteral("Type=wlan"));
        add(QStringLiteral("WLANInterfaceType=station"));
        add(QStringLiteral("SSID=%1").arg(ssidGlob(ssid)));
    } else {
        add(QStringLiteral("Name=en*"));
        add(QStringLiteral("Type=ether"));
    }
    add(QString());
    add(QStringLiteral("[Link]"));
    add(QStringLiteral("RequiredForOnline=%1").arg(wifi ? QStringLiteral("routable") : QStringLiteral("no")));
    if (mtu > 0)
        add(QStringLiteral("MTUBytes=%1").arg(mtu));
    add(QString());

    add(QStringLiteral("[Network]"));
    QString dhcp = QStringLiteral("no");
    if (dhcp4 && ipv6)
        dhcp = QStringLiteral("yes");
    else if (dhcp4)
        dhcp = QStringLiteral("ipv4");
    else if (ipv6)
        dhcp = QStringLiteral("ipv6");
    add(QStringLiteral("DHCP=%1").arg(dhcp));
    if (!ipv6) {
        add(QStringLiteral("IPv6AcceptRA=no"));
        add(QStringLiteral("LinkLocalAddressing=no"));
    }
    if (!dhcp4) {
        add(QStringLiteral("Address=%1").arg(address));
        if (!gateway.isEmpty())
            add(QStringLiteral("Gateway=%1").arg(gateway));
    }
    for (const QString &d : dns)
        add(QStringLiteral("DNS=%1").arg(d));
    if (!domains.isEmpty())
        add(QStringLiteral("Domains=%1").arg(domains.join(QLatin1Char(' '))));
    for (const QString &n : ntp)
        add(QStringLiteral("NTP=%1").arg(n));
    if (wifi)
        add(QStringLiteral("IgnoreCarrierLoss=3s")); // roaming between access points
    add(QString());

    if (dhcp4) {
        add(QStringLiteral("[DHCPv4]"));
        add(QStringLiteral("ClientIdentifier=mac"));
        add(QStringLiteral("RouteMetric=%1").arg(metric));
        add(QStringLiteral("UseDNS=%1").arg(yesNo(useDns)));
        add(QStringLiteral("UseDNR=%1").arg(yesNo(useDns)));
        add(QStringLiteral("UseDomains=%1").arg(yesNo(useDomains)));
        add(QStringLiteral("UseNTP=%1").arg(yesNo(useNtp)));
        add(QStringLiteral("UseRoutes=%1").arg(yesNo(useRoutes)));
        add(QStringLiteral("UseGateway=%1").arg(yesNo(useRoutes)));
        add(QStringLiteral("UseMTU=%1").arg(yesNo(useMtu)));
        add(QStringLiteral("UseHostname=%1").arg(yesNo(useHostname)));
        add(QStringLiteral("UseTimezone=%1").arg(yesNo(useTimezone)));
        add(QStringLiteral("UseSIP=%1").arg(yesNo(useSip)));
        add(QStringLiteral("UseCaptivePortal=%1").arg(yesNo(useCaptivePortal)));
        add(QString());
    }
    if (ipv6) {
        add(QStringLiteral("[DHCPv6]"));
        add(QStringLiteral("RouteMetric=%1").arg(metric));
        add(QStringLiteral("UseDNS=%1").arg(yesNo(useDns)));
        add(QStringLiteral("UseDNR=%1").arg(yesNo(useDns)));
        add(QStringLiteral("UseDomains=%1").arg(yesNo(useDomains)));
        add(QStringLiteral("UseNTP=%1").arg(yesNo(useNtp)));
        add(QStringLiteral("UseHostname=%1").arg(yesNo(useHostname)));
        add(QStringLiteral("UseSIP=%1").arg(yesNo(useSip)));
        add(QStringLiteral("UseCaptivePortal=%1").arg(yesNo(useCaptivePortal)));
        add(QString());
        add(QStringLiteral("[IPv6AcceptRA]"));
        add(QStringLiteral("RouteMetric=%1").arg(metric));
        add(QStringLiteral("UseDNS=%1").arg(yesNo(useDns)));
        add(QStringLiteral("UseDNR=%1").arg(yesNo(useDns)));
        add(QStringLiteral("UseDomains=%1").arg(yesNo(useDomains)));
        add(QStringLiteral("UseGateway=%1").arg(yesNo(useRoutes)));
        add(QStringLiteral("UseRoutePrefix=%1").arg(yesNo(useRoutes)));
        add(QStringLiteral("UseMTU=%1").arg(yesNo(useMtu)));
        add(QStringLiteral("UseCaptivePortal=%1").arg(yesNo(useCaptivePortal)));
        add(QString());
    }
    return o.join(QLatin1Char('\n')).toUtf8();
}

NetworkProfile NetworkProfile::fromNetworkFile(const QByteArray &text, const QString &target, const QString &ssid)
{
    const Ini ini = parse(text);
    NetworkProfile p;
    p.target = target;
    p.ssid = ssid;
    const QString net = QStringLiteral("Network");
    const QString v4 = QStringLiteral("DHCPv4");
    const QString ra = QStringLiteral("IPv6AcceptRA");

    const QString dhcp = last(ini, net, QStringLiteral("DHCP")).toLower();
    const QStringList addresses = list(ini, net, QStringLiteral("Address"));
    QString address4;
    for (const QString &a : addresses) {
        if (QHostAddress::parseSubnet(a).first.protocol() == QAbstractSocket::IPv4Protocol) {
            address4 = a;
            break;
        }
    }
    const bool dhcp4 = dhcp == QLatin1String("yes") || dhcp == QLatin1String("ipv4") || dhcp == QLatin1String("true") || dhcp == QLatin1String("both");
    p.ipv4 = dhcp4 || address4.isEmpty() ? QStringLiteral("dhcp") : QStringLiteral("manual");
    p.address = address4;
    QString gw = last(ini, net, QStringLiteral("Gateway"));
    if (gw.isEmpty())
        gw = last(ini, QStringLiteral("Route"), QStringLiteral("Gateway"));
    p.gateway = gw;
    const QString acceptRa = last(ini, net, QStringLiteral("IPv6AcceptRA")).toLower();
    const QString ll = last(ini, net, QStringLiteral("LinkLocalAddressing")).toLower();
    p.ipv6 = !(acceptRa == QLatin1String("no") || acceptRa == QLatin1String("false") || ll == QLatin1String("no") || ll == QLatin1String("ipv4"));

    // Fallbacks are systemd-networkd's defaults when a key is missing.
    p.useDns = boolOr(ini, v4, QStringLiteral("UseDNS"), true);
    p.useDomains = boolOr(ini, v4, QStringLiteral("UseDomains"), boolOr(ini, net, QStringLiteral("UseDomains"), false));
    p.useNtp = boolOr(ini, v4, QStringLiteral("UseNTP"), true);
    p.useRoutes = boolOr(ini, v4, QStringLiteral("UseRoutes"), true) && boolOr(ini, v4, QStringLiteral("UseGateway"), true);
    p.useMtu = boolOr(ini, v4, QStringLiteral("UseMTU"), boolOr(ini, ra, QStringLiteral("UseMTU"), true));
    p.useHostname = boolOr(ini, v4, QStringLiteral("UseHostname"), true);
    p.useTimezone = boolOr(ini, v4, QStringLiteral("UseTimezone"), false);
    p.useSip = boolOr(ini, v4, QStringLiteral("UseSIP"), true);
    p.useCaptivePortal = boolOr(ini, v4, QStringLiteral("UseCaptivePortal"), true);

    p.dns = list(ini, net, QStringLiteral("DNS"));
    p.domains = list(ini, net, QStringLiteral("Domains"));
    p.ntp = list(ini, net, QStringLiteral("NTP"));
    p.mtu = last(ini, QStringLiteral("Link"), QStringLiteral("MTUBytes")).toInt();
    return p;
}
