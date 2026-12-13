#include "enterpriseprofile.h"

#include <QFile>
#include <QRegularExpression>

namespace
{
QString str(const QVariantMap &m, const char *key, const QString &fallback = {})
{
    return m.value(QLatin1String(key), fallback).toString();
}

bool hasControlChars(const QString &s)
{
    return std::any_of(s.cbegin(), s.cend(), [](QChar c) { return c.unicode() < 0x20 || c.unicode() == 0x7f; });
}
}

EnterpriseProfile EnterpriseProfile::fromVariantMap(const QVariantMap &m)
{
    EnterpriseProfile p;
    p.ssid = str(m, "ssid");
    p.method = str(m, "method", p.method);
    p.phase2 = str(m, "phase2", p.phase2);
    p.identity = str(m, "identity");
    p.password = str(m, "password");
    p.anonymousIdentity = str(m, "anonymousIdentity");
    p.caMode = str(m, "caMode", p.caMode);
    p.caPem = str(m, "caPem");
    p.domainMask = str(m, "domainMask");
    p.autoConnect = m.value(QStringLiteral("autoConnect"), true).toBool();
    return p;
}

QVariantMap EnterpriseProfile::toVariantMap() const
{
    return {
        {QStringLiteral("ssid"), ssid},
        {QStringLiteral("method"), method},
        {QStringLiteral("phase2"), phase2},
        {QStringLiteral("identity"), identity},
        {QStringLiteral("password"), password},
        {QStringLiteral("anonymousIdentity"), anonymousIdentity},
        {QStringLiteral("caMode"), caMode},
        {QStringLiteral("caPem"), caPem},
        {QStringLiteral("domainMask"), domainMask},
        {QStringLiteral("autoConnect"), autoConnect},
    };
}

QStringList EnterpriseProfile::phase2Methods(const QString &method)
{
    if (method == QLatin1String("PEAP"))
        return {QStringLiteral("MSCHAPV2"), QStringLiteral("GTC")};
    if (method == QLatin1String("TTLS"))
        return {QStringLiteral("Tunneled-PAP"), QStringLiteral("Tunneled-MSCHAPv2"), QStringLiteral("Tunneled-MSCHAP"),
                QStringLiteral("Tunneled-CHAP"), QStringLiteral("MSCHAPV2")};
    return {};
}

QString EnterpriseProfile::systemCaBundle()
{
    static const char *const candidates[] = {
        "/etc/ssl/certs/ca-certificates.crt", // Arch, Debian/Ubuntu, Alpine
        "/etc/pki/tls/certs/ca-bundle.crt", // Fedora/RHEL
        "/etc/ssl/ca-bundle.pem", // openSUSE
    };
    for (const char *c : candidates) {
        if (QFile::exists(QLatin1String(c)))
            return QLatin1String(c);
    }
    return {};
}

QString EnterpriseProfile::validate() const
{
    const QByteArray ssidBytes = ssid.toUtf8();
    if (ssidBytes.isEmpty() || ssidBytes.size() > 32)
        return QStringLiteral("The network name must be 1 to 32 bytes.");
    if (method != QLatin1String("PEAP") && method != QLatin1String("TTLS"))
        return QStringLiteral("Unsupported EAP method “%1”.").arg(method);
    if (!phase2Methods(method).contains(phase2))
        return QStringLiteral("“%1” is not a valid inner method for %2.").arg(phase2, method);
    for (const QString *f : {&ssid, &identity, &password, &anonymousIdentity, &domainMask}) {
        if (hasControlChars(*f))
            return QStringLiteral("Line breaks and control characters are not allowed.");
        if (f->size() > 512)
            return QStringLiteral("A field is too long.");
    }
    if (!identity.isEmpty() && identity.trimmed() != identity)
        return QStringLiteral("The user name has leading or trailing spaces.");
    static const QRegularExpression maskRe(QStringLiteral("^[A-Za-z0-9*.-]+(;[A-Za-z0-9*.-]+)*$"));
    if (!domainMask.isEmpty() && !maskRe.match(domainMask).hasMatch())
        return QStringLiteral("The server domain may only contain letters, digits, '-', '.', '*' and ';'.");

    if (caMode == QLatin1String("system")) {
        if (systemCaBundle().isEmpty())
            return QStringLiteral("No system CA bundle found; choose a certificate file.");
        // Any publicly trusted certificate would pass without a domain check.
        if (domainMask.isEmpty())
            return QStringLiteral("With the system certificates, the server domain is required (e.g. radius.example.ac.uk).");
    } else if (caMode == QLatin1String("pem")) {
        static const QRegularExpression pemRe(QStringLiteral(
            "^\\s*(-----BEGIN CERTIFICATE-----\\r?\\n[A-Za-z0-9+/=\\r\\n]+-----END CERTIFICATE-----\\s*)+$"));
        if (caPem.size() > 512 * 1024 || !pemRe.match(caPem).hasMatch())
            return QStringLiteral("The CA file must contain PEM certificates (-----BEGIN CERTIFICATE-----).");
    } else if (caMode != QLatin1String("none")) {
        return QStringLiteral("Unknown certificate option “%1”.").arg(caMode);
    }
    return {};
}

QString EnterpriseProfile::outerIdentity() const
{
    if (!anonymousIdentity.isEmpty())
        return anonymousIdentity;
    const int at = identity.indexOf(QLatin1Char('@'));
    if (at >= 0)
        return QStringLiteral("anonymous") + identity.mid(at); // eduroam convention
    return identity;
}

QByteArray EnterpriseProfile::toIwdFile() const
{
    const QString m = method; // PEAP or TTLS: key prefix EAP-PEAP-* / EAP-TTLS-*
    QStringList out;
    out << QStringLiteral("# Written by the iwd-networkd Plasma applet");
    out << QStringLiteral("[Security]");
    out << QStringLiteral("EAP-Method=%1").arg(m);
    if (!outerIdentity().isEmpty())
        out << QStringLiteral("EAP-Identity=%1").arg(outerIdentity());
    if (caMode == QLatin1String("system"))
        out << QStringLiteral("EAP-%1-CACert=%2").arg(m, systemCaBundle());
    else if (caMode == QLatin1String("pem"))
        out << QStringLiteral("EAP-%1-CACert=embed:ca_cert").arg(m);
    if (!domainMask.isEmpty())
        out << QStringLiteral("EAP-%1-ServerDomainMask=%2").arg(m, domainMask);
    out << QStringLiteral("EAP-%1-Phase2-Method=%2").arg(m, phase2);
    if (!identity.isEmpty())
        out << QStringLiteral("EAP-%1-Phase2-Identity=%2").arg(m, identity);
    if (!password.isEmpty())
        out << QStringLiteral("EAP-%1-Phase2-Password=%2").arg(m, password);
    out << QString();
    out << QStringLiteral("[Settings]");
    out << QStringLiteral("AutoConnect=%1").arg(autoConnect ? QStringLiteral("true") : QStringLiteral("false"));
    if (caMode == QLatin1String("pem")) {
        out << QString();
        out << QStringLiteral("[@pem@ca_cert]");
        QString pem = caPem;
        pem.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        out << pem.trimmed();
    }
    return (out.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8();
}

QString EnterpriseProfile::iwdFileName(const QString &ssid, const QString &type)
{
    const QByteArray bytes = ssid.toUtf8();
    const bool plain = !bytes.isEmpty() && std::all_of(bytes.cbegin(), bytes.cend(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == ' ';
    });
    if (plain)
        return QString::fromUtf8(bytes) + QLatin1Char('.') + type;
    return QLatin1Char('=') + QString::fromLatin1(bytes.toHex()) + QLatin1Char('.') + type;
}
