#pragma once
#include <QByteArray>
#include <QString>
#include <QVariantMap>

// Settings for an 802.1X (WPA-Enterprise) network, turned into an iwd
// provisioning file (/var/lib/iwd/<ssid>.8021x, see iwd.network(5)).
// Shared by the applet (to build the request) and the root helper, which
// validates again and writes the file. Qt Core only.
struct EnterpriseProfile {
    QString ssid;
    QString method = QStringLiteral("PEAP"); // PEAP or TTLS
    QString phase2 = QStringLiteral("MSCHAPV2"); // PEAP: MSCHAPV2, GTC; TTLS: Tunneled-PAP, Tunneled-MSCHAPv2, Tunneled-MSCHAP, Tunneled-CHAP, MSCHAPV2
    QString identity; // inner user name; empty: iwd asks at connect time
    QString password; // empty: iwd asks at connect time
    QString anonymousIdentity; // outer identity; empty: derived from identity
    QString caMode = QStringLiteral("system"); // system, pem, none
    QString caPem; // certificate(s) when caMode == pem
    QString domainMask; // server certificate domain mask(s), ';'-separated
    bool autoConnect = true;

    static EnterpriseProfile fromVariantMap(const QVariantMap &map);
    QVariantMap toVariantMap() const;

    // Empty when valid, otherwise a user-facing message.
    QString validate() const;
    // The provisioning file. Only meaningful when validate() is empty.
    QByteArray toIwdFile() const;
    // The outer identity actually sent: "anonymous@realm" for user@realm.
    QString outerIdentity() const;

    // iwd's file name for an SSID and type (src/storage.c).
    static QString iwdFileName(const QString &ssid, const QString &type);
    // First CA bundle found on this system (Arch/Debian/Fedora/openSUSE paths).
    static QString systemCaBundle();
    static QStringList phase2Methods(const QString &method);
};
