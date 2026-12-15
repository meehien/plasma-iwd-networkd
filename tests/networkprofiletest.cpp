// Unit tests for NetworkProfile: validation, the generated .network file,
// reading files back, SSID matching and file names.
#include <QFile>
#include <QTest>

#include "networkprofile.h"

class NetworkProfileTest : public QObject
{
    Q_OBJECT

    static NetworkProfile wifi(const QString &ssid = QStringLiteral("HomeNet"))
    {
        NetworkProfile p;
        p.target = QStringLiteral("wifi");
        p.ssid = ssid;
        return p;
    }

private Q_SLOTS:
    void defaultsTakeEverything()
    {
        const QByteArray f = wifi().toNetworkFile();
        QVERIFY(f.contains("SSID=HomeNet"));
        QVERIFY(f.contains("DHCP=yes"));
        for (const char *key : {"UseDNS=yes", "UseDNR=yes", "UseDomains=yes", "UseNTP=yes", "UseRoutes=yes", "UseGateway=yes", "UseMTU=yes",
                                "UseHostname=yes", "UseTimezone=yes", "UseSIP=yes", "UseCaptivePortal=yes", "ClientIdentifier=mac",
                                "RouteMetric=600", "[DHCPv6]", "[IPv6AcceptRA]", "UseRoutePrefix=yes"})
            QVERIFY2(f.contains(key), key);
        QVERIFY(!f.contains("Address="));
    }

    void shippedDefaultsMatchProfileDefaults()
    {
        // The files netswitch installs read back as the profile's defaults,
        // so "Reset to defaults" and a fresh install agree.
        for (const auto &[file, target] : {std::pair{"25-wireless.network", "wifi"}, std::pair{"20-wired.network", "wired"}}) {
            QFile f(QStringLiteral(MIGRATION_DIR "/etc/systemd/network/") + QLatin1String(file));
            QVERIFY(f.open(QIODevice::ReadOnly));
            const NetworkProfile read = NetworkProfile::fromNetworkFile(f.readAll(), QLatin1String(target), QStringLiteral("x"));
            NetworkProfile def;
            def.target = QLatin1String(target);
            def.ssid = QStringLiteral("x");
            QCOMPARE(read.toVariantMap(), def.toVariantMap());
        }
    }

    void roundTrip()
    {
        NetworkProfile p = wifi(QStringLiteral("Café 6G"));
        p.ipv4 = QStringLiteral("manual");
        p.address = QStringLiteral("192.0.2.10/24");
        p.gateway = QStringLiteral("192.0.2.1");
        p.ipv6 = false;
        p.useDns = false;
        p.useDomains = false;
        p.useTimezone = false;
        p.dns = {QStringLiteral("9.9.9.9"), QStringLiteral("2620:fe::fe")};
        p.domains = {QStringLiteral("corp.example"), QStringLiteral("~internal")};
        p.ntp = {QStringLiteral("time.example.org"), QStringLiteral("192.0.2.123")};
        p.mtu = 1400;
        QCOMPARE(p.validate(), QString());
        const QByteArray f = p.toNetworkFile();
        QVERIFY(f.contains("DHCP=no"));
        QVERIFY(f.contains("IPv6AcceptRA=no"));
        QVERIFY(f.contains("MTUBytes=1400"));
        QVERIFY(f.contains("Domains=corp.example ~internal"));
        QVERIFY(!f.contains("[DHCPv4]")); // no DHCP: nothing to take from it
        const NetworkProfile back = NetworkProfile::fromNetworkFile(f, p.target, p.ssid);
        // Use…= flags are not written without DHCP, so they read back as networkd's defaults.
        QCOMPARE(back.ipv4, p.ipv4);
        QCOMPARE(back.address, p.address);
        QCOMPARE(back.gateway, p.gateway);
        QCOMPARE(back.ipv6, false);
        QCOMPARE(back.dns, p.dns);
        QCOMPARE(back.domains, p.domains);
        QCOMPARE(back.ntp, p.ntp);
        QCOMPARE(back.mtu, 1400);

        NetworkProfile d = wifi();
        d.useDomains = false;
        d.useNtp = false;
        d.useTimezone = false;
        d.ntp = {QStringLiteral("pool.ntp.org")};
        QCOMPARE(NetworkProfile::fromNetworkFile(d.toNetworkFile(), d.target, d.ssid).toVariantMap(), d.toVariantMap());
    }

    void legacyStaticFile()
    {
        // As netswitch.sh converts a manual NetworkManager profile.
        const QByteArray f = "[Match]\nType=wlan\nSSID=Caf?_6G\n\n[Network]\nAddress=192.0.2.10/24\nGateway=192.0.2.1\nDNS=192.0.2.1\nDNS=1.1.1.1\n";
        const NetworkProfile p = NetworkProfile::fromNetworkFile(f, QStringLiteral("wifi"), QStringLiteral("Café 6G"));
        QCOMPARE(p.ipv4, QStringLiteral("manual"));
        QCOMPARE(p.address, QStringLiteral("192.0.2.10/24"));
        QCOMPARE(p.dns, QStringList({QStringLiteral("192.0.2.1"), QStringLiteral("1.1.1.1")}));
        QVERIFY(!p.useDomains); // networkd's default when the key is absent
    }

    void validation_data()
    {
        QTest::addColumn<QVariantMap>("change");
        QTest::addColumn<bool>("ok");
        QTest::newRow("defaults") << QVariantMap{} << true;
        QTest::newRow("no ssid") << QVariantMap{{QStringLiteral("ssid"), QString()}} << false;
        QTest::newRow("long ssid") << QVariantMap{{QStringLiteral("ssid"), QString(33, QLatin1Char('a'))}} << false;
        QTest::newRow("wired needs no ssid") << QVariantMap{{QStringLiteral("target"), QStringLiteral("wired")}, {QStringLiteral("ssid"), QString()}} << true;
        QTest::newRow("bad target") << QVariantMap{{QStringLiteral("target"), QStringLiteral("vpn")}} << false;
        QTest::newRow("manual no address") << QVariantMap{{QStringLiteral("ipv4"), QStringLiteral("manual")}} << false;
        QTest::newRow("manual no prefix") << QVariantMap{{QStringLiteral("ipv4"), QStringLiteral("manual")}, {QStringLiteral("address"), QStringLiteral("192.0.2.1")}} << false;
        QTest::newRow("manual v6 address") << QVariantMap{{QStringLiteral("ipv4"), QStringLiteral("manual")}, {QStringLiteral("address"), QStringLiteral("fd00::1/64")}} << false;
        QTest::newRow("manual ok") << QVariantMap{{QStringLiteral("ipv4"), QStringLiteral("manual")}, {QStringLiteral("address"), QStringLiteral("192.0.2.1/24")}} << true;
        QTest::newRow("bad gateway") << QVariantMap{{QStringLiteral("ipv4"), QStringLiteral("manual")}, {QStringLiteral("address"), QStringLiteral("192.0.2.1/24")}, {QStringLiteral("gateway"), QStringLiteral("router")}} << false;
        QTest::newRow("dns text") << QVariantMap{{QStringLiteral("dns"), QStringLiteral("1.1.1.1, 2606:4700:4700::1111")}} << true;
        QTest::newRow("dns name") << QVariantMap{{QStringLiteral("dns"), QStringLiteral("dns.google")}} << false;
        QTest::newRow("dns injection") << QVariantMap{{QStringLiteral("dns"), QStringList{QStringLiteral("1.1.1.1\n[Match]")}}} << false;
        QTest::newRow("domains") << QVariantMap{{QStringLiteral("domains"), QStringLiteral("corp.example ~internal ~.")}} << true;
        QTest::newRow("bad domain") << QVariantMap{{QStringLiteral("domains"), QStringLiteral("corp_example!")}} << false;
        QTest::newRow("domain injection") << QVariantMap{{QStringLiteral("domains"), QStringList{QStringLiteral("a.example\nDNS=6.6.6.6")}}} << false;
        QTest::newRow("ntp name and ip") << QVariantMap{{QStringLiteral("ntp"), QStringLiteral("time.example.org 192.0.2.5")}} << true;
        QTest::newRow("two ntp names") << QVariantMap{{QStringLiteral("ntp"), QStringLiteral("time example")}} << true;
        QTest::newRow("bad ntp chars") << QVariantMap{{QStringLiteral("ntp"), QStringLiteral("ti$me")}} << false;
        QTest::newRow("mtu") << QVariantMap{{QStringLiteral("mtu"), 1500}} << true;
        QTest::newRow("mtu low") << QVariantMap{{QStringLiteral("mtu"), 500}} << false;
        QTest::newRow("mtu v6") << QVariantMap{{QStringLiteral("mtu"), 1000}} << false;
        QTest::newRow("mtu v4 only") << QVariantMap{{QStringLiteral("mtu"), 1000}, {QStringLiteral("ipv6"), false}} << true;
    }

    void validation()
    {
        QFETCH(QVariantMap, change);
        QFETCH(bool, ok);
        QVariantMap m = wifi().toVariantMap();
        for (auto it = change.cbegin(); it != change.cend(); ++it)
            m.insert(it.key(), it.value());
        const QString err = NetworkProfile::fromVariantMap(m).validate();
        QCOMPARE(err.isEmpty(), ok);
    }

    void ssidGlobAndFileNames()
    {
        QCOMPARE(NetworkProfile::ssidGlob(QStringLiteral("HomeNet")), QStringLiteral("HomeNet"));
        QCOMPARE(NetworkProfile::ssidGlob(QStringLiteral("My Net*[1]")), QStringLiteral("My?Net??1?"));
        QCOMPARE(NetworkProfile::ssidGlob(QStringLiteral("!neg\nline")), QStringLiteral("?neg?line"));
        QVERIFY(!wifi(QStringLiteral("a\nDNS=6.6.6.6")).toNetworkFile().contains("\nDNS=6.6.6.6"));

        QCOMPARE(wifi().fileName(), QStringLiteral("24-wireless-HomeNet.network"));
        const QString a = wifi(QStringLiteral("my net")).fileName();
        const QString b = wifi(QStringLiteral("my_net")).fileName();
        QVERIFY(a != b);
        QVERIFY(a.startsWith(QLatin1String("24-wireless-my_net-")));
        QVERIFY(!wifi(QStringLiteral("../../etc/passwd")).fileName().contains(QLatin1Char('/')));
        NetworkProfile wired;
        wired.target = QStringLiteral("wired");
        QCOMPARE(wired.fileName(), QStringLiteral("19-wired.network"));
        // Ours sort before the shipped defaults, so they win.
        QVERIFY(wired.fileName() < NetworkProfile::defaultsFileName(QStringLiteral("wired")));
        QVERIFY(a < NetworkProfile::defaultsFileName(QStringLiteral("wifi")));

        QVERIFY(NetworkProfile::validInterfaceName(QStringLiteral("wlan0")));
        QVERIFY(!NetworkProfile::validInterfaceName(QStringLiteral("wlan0; rm -rf /")));
        QVERIFY(!NetworkProfile::validInterfaceName(QStringLiteral("..")));
        QVERIFY(!NetworkProfile::validInterfaceName(QStringLiteral("averyveryverylongname")));
    }
};

QTEST_GUILESS_MAIN(NetworkProfileTest)
#include "networkprofiletest.moc"
