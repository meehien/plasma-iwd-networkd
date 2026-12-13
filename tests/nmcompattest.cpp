// Tests for the org.kde.plasma.networkmanagement compatibility module:
// decision logic against plasma-nm's rules, the connectivity probe, and the
// QML types as plasma-welcome uses them. Run through tests/run-tests.sh.
#include <QDir>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

#include "nmcompatstate.h"

using namespace Qt::StringLiterals;
using S = NmCompatState;

static LinkItem link(const QString &name, const QString &type, const QString &kind, const QString &oper, const QString &admin = u"configured"_s,
                     const QString &ssid = {})
{
    LinkItem l;
    l.name = name;
    l.type = type;
    l.kind = kind;
    l.operState = oper;
    l.adminState = admin;
    l.ssid = ssid;
    return l;
}

class NmCompatTest : public QObject
{
    Q_OBJECT
    QTemporaryDir m_config;

    void writeSettings(const QVariantMap &values)
    {
        QSettings s(QSettings::IniFormat, QSettings::UserScope, u"plasma-iwd-networkd"_s);
        s.clear();
        s.beginGroup(u"Connectivity"_s);
        for (auto it = values.cbegin(); it != values.cend(); ++it)
            s.setValue(it.key(), it.value());
        s.sync();
    }

private Q_SLOTS:
    void initTestCase()
    {
        qputenv("XDG_CONFIG_HOME", m_config.path().toUtf8());
        writeSettings({{u"Uri"_s, u"http://127.0.0.1:18080/ok"_s}});
    }

    // ---- decision logic -------------------------------------------------------
    void wirelessBuckets_data()
    {
        QTest::addColumn<int>("strength");
        QTest::addColumn<QString>("icon");
        QTest::addColumn<QString>("tooltip");
        QTest::newRow("0") << 0 << u"network-wireless-0"_s << u"network-wireless-connected-00"_s;
        QTest::newRow("5") << 5 << u"network-wireless-20"_s << u"network-wireless-connected-20"_s;
        QTest::newRow("62") << 62 << u"network-wireless-80"_s << u"network-wireless-connected-80"_s;
        QTest::newRow("99") << 99 << u"network-wireless-100"_s << u"network-wireless-connected-100"_s;
        QTest::newRow("100") << 100 << u"network-wireless-100"_s << u"network-wireless-connected-100"_s;
    }
    void wirelessBuckets()
    {
        QFETCH(int, strength);
        QFETCH(QString, icon);
        QFETCH(QString, tooltip);
        QString tip;
        QCOMPARE(S::wirelessIcon(strength, &tip), icon);
        QCOMPARE(tip, tooltip);
    }

    void networkdNotRunning()
    {
        S::Inputs in;
        const auto out = S::evaluate(in);
        QCOMPARE(out.level, S::Level::Unavailable);
        QCOMPARE(out.icon, u"network-unavailable"_s);
        QCOMPARE(out.activeConnections, u"systemd-networkd service is not running"_s);
    }

    void wifiConnected()
    {
        S::Inputs in;
        in.networkdAvailable = true;
        in.links = {link(u"wlan0"_s, u"wlan"_s, {}, u"routable"_s, u"configured"_s, u"eduroam"_s)};
        in.iwdInterface = u"wlan0"_s;
        in.iwdState = u"connected"_s;
        in.iwdConnectedName = u"eduroam"_s;
        in.iwdStrength = 62;
        in.connectivity = S::Full;
        const auto out = S::evaluate(in);
        QCOMPARE(out.level, S::Level::Routable);
        QVERIFY(!out.connecting);
        QCOMPARE(out.icon, u"network-wireless-80"_s);
        QCOMPARE(out.tooltipIcon, u"network-wireless-connected-80"_s);
        QCOMPARE(out.activeConnections, u"Wi-Fi: Connected to eduroam"_s);
        in.connectivity = S::Portal;
        QCOMPARE(S::evaluate(in).activeConnections, u"Wi-Fi: Connected to eduroam (log in required)"_s);
        in.connectivity = S::Limited;
        QCOMPARE(S::evaluate(in).activeConnections, u"Wi-Fi: Connected to eduroam (limited connectivity)"_s);
    }

    void wiredWinsAndSortOrder()
    {
        S::Inputs in;
        in.networkdAvailable = true;
        // given in "wrong" order: output is sorted wired, wireless, ..., WireGuard
        in.links = {link(u"wg0"_s, u"none"_s, u"wireguard"_s, u"routable"_s), link(u"wlan0"_s, u"wlan"_s, {}, u"routable"_s, u"configured"_s, u"Home"_s),
                    link(u"enp1s0"_s, u"ether"_s, {}, u"routable"_s)};
        in.iwdInterface = u"wlan0"_s;
        in.iwdState = u"connected"_s;
        in.iwdConnectedName = u"Home"_s;
        in.iwdStrength = 90;
        const auto out = S::evaluate(in);
        QCOMPARE(out.icon, u"network-wired-activated"_s);
        QCOMPARE(out.activeConnections, u"Wired Ethernet: Connected to enp1s0\nWi-Fi: Connected to Home\nWireGuard: Connected to wg0"_s);
    }

    void wireguardDoesNotDecideIcon()
    {
        S::Inputs in;
        in.networkdAvailable = true;
        in.links = {link(u"wg0"_s, u"none"_s, u"wireguard"_s, u"routable"_s), link(u"wlan0"_s, u"wlan"_s, {}, u"no-carrier"_s)};
        in.iwdInterface = u"wlan0"_s;
        in.iwdState = u"disconnected"_s;
        in.iwdHasDevice = true;
        in.iwdWifiEnabled = true;
        const auto out = S::evaluate(in);
        QCOMPARE(out.icon, u"network-wireless-disconnected"_s);
        QCOMPARE(out.tooltipIcon, u"network-wireless-connected-00"_s);
        QCOMPARE(out.activeConnections, u"WireGuard: Connected to wg0"_s);
    }

    void connecting()
    {
        S::Inputs in;
        in.networkdAvailable = true;
        in.links = {link(u"wlan0"_s, u"wlan"_s, {}, u"dormant"_s)};
        in.iwdInterface = u"wlan0"_s;
        in.iwdState = u"connecting"_s;
        in.iwdConnectedName = u"Cafe"_s;
        in.iwdHasDevice = in.iwdWifiEnabled = true;
        auto out = S::evaluate(in);
        QVERIFY(out.connecting);
        QCOMPARE(out.activeConnections, u"Wi-Fi: Connecting to Cafe"_s);
        QCOMPARE(out.icon, u"network-wireless-disconnected"_s);

        // cable in, DHCP still running
        in.links = {link(u"enp1s0"_s, u"ether"_s, {}, u"carrier"_s, u"configuring"_s)};
        in.iwdState = u"disconnected"_s;
        in.iwdHasDevice = false;
        out = S::evaluate(in);
        QVERIFY(out.connecting);
        QCOMPARE(out.icon, u"network-wired-disconnected"_s);
        QCOMPARE(out.activeConnections, u"Wired Ethernet: Connecting to enp1s0"_s);
        QCOMPARE(out.level, S::Level::None);
    }

    void nothing()
    {
        S::Inputs in;
        in.networkdAvailable = true;
        auto out = S::evaluate(in);
        QCOMPARE(out.icon, u"network-unavailable"_s);
        QCOMPARE(out.activeConnections, u"Disconnected"_s);
        QCOMPARE(out.level, S::Level::None);
        in.links = {link(u"enp1s0"_s, u"ether"_s, {}, u"degraded"_s)};
        QCOMPARE(S::evaluate(in).level, S::Level::LinkLocal);
    }

    void bridgeWithCarrier()
    {
        S::Inputs in;
        in.networkdAvailable = true;
        in.links = {link(u"br0"_s, u"ether"_s, u"bridge"_s, u"routable"_s)};
        const auto out = S::evaluate(in);
        QCOMPARE(out.icon, u"network-wired-activated"_s);
        QCOMPARE(out.activeConnections, u"Virtual (bridge): Connected to br0"_s);
    }

    // ---- connectivity probe (real networkd: dummy0 is managed and routable) ----
    void probe_data()
    {
        QTest::addColumn<QVariantMap>("settings");
        QTest::addColumn<int>("expected");
        QTest::newRow("online") << QVariantMap{{u"Uri"_s, u"http://127.0.0.1:18080/ok"_s}} << int(S::Full);
        QTest::newRow("redirect = portal") << QVariantMap{{u"Uri"_s, u"http://127.0.0.1:18080/redirect"_s}} << int(S::Portal);
        QTest::newRow("login page = portal") << QVariantMap{{u"Uri"_s, u"http://127.0.0.1:18080/login"_s}} << int(S::Portal);
        QTest::newRow("no answer = limited") << QVariantMap{{u"Uri"_s, u"http://127.0.0.1:18089/ok"_s}} << int(S::Limited);
        QTest::newRow("custom response") << QVariantMap{{u"Uri"_s, u"http://127.0.0.1:18080/login"_s}, {u"Response"_s, u"<html>Please"_s}} << int(S::Full);
        QTest::newRow("check disabled = full") << QVariantMap{{u"Enabled"_s, false}, {u"Uri"_s, u"http://127.0.0.1:18089/ok"_s}} << int(S::Full);
    }
    void probe()
    {
        QFETCH(QVariantMap, settings);
        QFETCH(int, expected);
        writeSettings(settings);
        S state;
        QTRY_COMPARE_WITH_TIMEOUT(state.connectivity(), expected, 20000);
        QCOMPARE(state.checkUrl(), QUrl(settings.value(u"Uri"_s).toString()));
    }

    // ---- QML, the way plasma-welcome uses it -----------------------------------
    void qmlAsPlasmaWelcome()
    {
        writeSettings({{u"Uri"_s, u"http://127.0.0.1:18080/ok"_s}});
        QQmlEngine engine;
        QQmlComponent c(&engine);
        // src/qml/pages/network/PlasmaNM.qml + PlasmaNMLoader's bindings in plasma-welcome 6.8.4
        c.setData(R"(
            import QtQuick
            import org.kde.plasma.networkmanagement as PlasmaNM
            Item {
                readonly property var networkStatus: PlasmaNM.NetworkStatus {}
                readonly property var connectionIcon: PlasmaNM.ConnectionIcon {}
                readonly property bool statusConnected: networkStatus.connectivity === 4
                readonly property bool iconConnecting: connectionIcon.connecting
                readonly property string icon: connectionIcon.connectionIcon
                readonly property int activated: PlasmaNM.Enums.Activated
                readonly property int sae: PlasmaNM.Enums.SAE
                readonly property int unknownSecurity: PlasmaNM.Enums.UnknownSecurity
            })",
                  QUrl(u"file:///welcome.qml"_s));
        std::unique_ptr<QObject> o(c.create());
        QVERIFY2(o, qPrintable(c.errorString()));
        QTRY_VERIFY_WITH_TIMEOUT(o->property("statusConnected").toBool(), 20000);
        QVERIFY(!o->property("icon").toString().isEmpty());
        QCOMPARE(o->property("activated").toInt(), 2);
        QCOMPARE(o->property("sae").toInt(), 8);
        QCOMPARE(o->property("unknownSecurity").toInt(), -1);

        // ConnectionIcon.connectivity is set by the user, like in plasma-nm's applet
        QObject *icon = o->property("connectionIcon").value<QObject *>();
        const QString plain = icon->property("connectionIcon").toString();
        icon->setProperty("connectivity", 3);
        QCOMPARE(icon->property("connectionIcon").toString(), plain + u"-limited"_s);
        icon->setProperty("connectivity", 4);
        QCOMPARE(icon->property("connectionIcon").toString(), plain);
    }
};

QTEST_GUILESS_MAIN(NmCompatTest)
#include "nmcompattest.moc"
