// Backend tests: IwdManager against tests/mock_iwd.py, NetworkdManager against a
// real systemd-networkd. Both on the system bus; run through tests/run-tests.sh.
#include <QDBusConnection>
#include <QDBusMessage>
#include <QProcess>
#include <KAuth/Action>
#include <KAuth/ExecuteJob>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QTest>

#include "iwdmanager.h"
#include "networkdmanager.h"
#include "networkprofile.h"

using namespace Qt::StringLiterals;

class BackendTest : public QObject
{
    Q_OBJECT

    IwdManager *iwd = nullptr;
    NetworkdManager *nd = nullptr;

    int row(const QString &name) const
    {
        const auto &nets = iwd->networks()->networks();
        for (int i = 0; i < nets.size(); ++i)
            if (nets[i].name == name)
                return i;
        return -1;
    }
    NetworkItem net(const QString &name) const
    {
        const int r = row(name);
        return r < 0 ? NetworkItem{} : iwd->networks()->networks().at(r);
    }
    QVariant role(const QString &name, int role) const
    {
        return iwd->networks()->data(iwd->networks()->index(row(name)), role);
    }

private Q_SLOTS:
    void initTestCase()
    {
        iwd = new IwdManager(this);
        nd = new NetworkdManager(this);
        QTRY_VERIFY(iwd->available());
        QTRY_VERIFY(nd->available());
    }

    void initialState()
    {
        QVERIFY(iwd->hasDevice());
        QCOMPARE(iwd->interfaceName(), u"wlan0"_s);
        QVERIFY(iwd->adapterModel().contains(u"BE20"_s));
        QVERIFY(iwd->wifiEnabled());
        QCOMPARE(iwd->state(), u"disconnected"_s);
        QTRY_COMPARE(iwd->networks()->rowCount(), 5);
        // iwd's order is kept: known network first
        QCOMPARE(iwd->networks()->networks().first().name, u"HomeNet"_s);
        QVERIFY(role(u"HomeNet"_s, NetworkModel::KnownRole).toBool());
        QCOMPARE(role(u"HomeNet"_s, NetworkModel::SignalDbmRole).toInt(), -45);
        QCOMPARE(role(u"HomeNet"_s, NetworkModel::StrengthRole).toInt(), 100);
        QCOMPARE(role(u"Faraway"_s, NetworkModel::StrengthRole).toInt(), 24);
        QVERIFY(!role(u"Cafe Free"_s, NetworkModel::SecuredRole).toBool());
        QVERIFY(role(u"Eduroam"_s, NetworkModel::SecuredRole).toBool());
        QVERIFY(!role(u"HomeNet"_s, NetworkModel::LastConnectedRole).toString().isEmpty());
    }

    void scanFindsNewNetwork()
    {
        QSignalSpy scanning(iwd, &IwdManager::scanningChanged);
        iwd->scan();
        QTRY_VERIFY(iwd->scanning());
        QTRY_VERIFY(!iwd->scanning());
        QTRY_VERIFY(row(u"Upstairs"_s) >= 0);
        QCOMPARE(iwd->networks()->rowCount(), 6);
    }

    void connectOpen()
    {
        iwd->connectNetwork(net(u"Cafe Free"_s).path);
        QCOMPARE(iwd->busyPath(), net(u"Cafe Free"_s).path);
        QTRY_COMPARE(iwd->state(), u"connected"_s);
        QCOMPARE(iwd->connectedName(), u"Cafe Free"_s);
        QVERIFY(!iwd->connectedSecured());
        QTRY_VERIFY(iwd->busyPath().isEmpty());
        QTRY_COMPARE(iwd->networks()->networks().first().name, u"Cafe Free"_s); // connected moves to top
        QTRY_VERIFY(net(u"Cafe Free"_s).connected);
        QTRY_VERIFY(!net(u"Cafe Free"_s).knownPath.isEmpty());
        QVERIFY(iwd->lastError().isEmpty());
    }

    void wrongPassphrase()
    {
        QSignalSpy prompt(iwd, &IwdManager::pendingPassphraseChanged);
        const QString path = net(u"Neighbour 5G"_s).path;
        iwd->connectNetwork(path);
        QTRY_COMPARE(iwd->pendingPassphrasePath(), path);
        iwd->providePassphrase(u"not the one"_s);
        QVERIFY(iwd->pendingPassphrasePath().isEmpty());
        QTRY_VERIFY(!iwd->lastError().isEmpty());
        QVERIFY2(iwd->lastError().contains(u"Check the passphrase"_s), qPrintable(iwd->lastError()));
        QVERIFY(iwd->lastError().contains(u"Neighbour 5G"_s));
        QTRY_VERIFY(iwd->busyPath().isEmpty());
        QCOMPARE(iwd->state(), u"disconnected"_s); // previous connection was dropped
        QVERIFY(!net(u"Neighbour 5G"_s).connected);
        QVERIFY(net(u"Neighbour 5G"_s).knownPath.isEmpty());
    }

    void cancelPassphraseIsSilent()
    {
        iwd->clearError();
        const QString path = net(u"Neighbour 5G"_s).path;
        iwd->connectNetwork(path);
        QTRY_COMPARE(iwd->pendingPassphrasePath(), path);
        iwd->cancelPassphrase();
        QTRY_VERIFY(iwd->busyPath().isEmpty());
        QTest::qWait(300);
        QVERIFY2(iwd->lastError().isEmpty(), qPrintable(iwd->lastError()));
        QCOMPARE(iwd->state(), u"disconnected"_s);
    }

    void correctPassphrase()
    {
        const QString path = net(u"Neighbour 5G"_s).path;
        QSignalSpy connectedSpy(iwd, &IwdManager::connected);
        iwd->connectNetwork(path);
        QTRY_COMPARE(iwd->pendingPassphrasePath(), path);
        iwd->providePassphrase(u"correct horse"_s);
        QTRY_COMPARE(iwd->state(), u"connected"_s);
        QCOMPARE(iwd->connectedName(), u"Neighbour 5G"_s);
        QVERIFY(iwd->connectedSecured());
        QTRY_COMPARE(connectedSpy.count(), 1);
        QTRY_VERIFY(!net(u"Neighbour 5G"_s).knownPath.isEmpty());
        QTRY_VERIFY(iwd->connectedStrength() > 0);
        QVERIFY(iwd->lastError().isEmpty());
    }

    void enterpriseNeedsProvisioning()
    {
        iwd->connectNetwork(net(u"Eduroam"_s).path);
        QTRY_VERIFY(!iwd->lastError().isEmpty());
        QVERIFY2(iwd->lastError().contains(u"enterprise network"_s), qPrintable(iwd->lastError()));
        QCOMPARE(iwd->connectedName(), u"Neighbour 5G"_s); // still connected
        iwd->clearError();
    }

    void autoConnectAndForget()
    {
        const QString path = net(u"HomeNet"_s).path;
        QVERIFY(net(u"HomeNet"_s).autoConnect);
        iwd->setAutoConnect(path, false);
        QTRY_VERIFY(!net(u"HomeNet"_s).autoConnect);
        iwd->forget(path);
        QTRY_VERIFY(net(u"HomeNet"_s).knownPath.isEmpty());
        QVERIFY(row(u"HomeNet"_s) >= 0); // still in range, just not saved
    }

    void forgetConnectedDisconnects()
    {
        iwd->forget(net(u"Neighbour 5G"_s).path);
        QTRY_COMPARE(iwd->state(), u"disconnected"_s);
        QVERIFY(iwd->connectedName().isEmpty());
    }

    void hiddenNetwork()
    {
        iwd->connectHidden(u"Secret"_s);
        QTRY_VERIFY(iwd->pendingPassphrasePath().endsWith(u"_psk"_s));
        iwd->providePassphrase(u"correct horse"_s);
        QTRY_COMPARE(iwd->state(), u"connected"_s);
        QCOMPARE(iwd->connectedName(), u"Secret"_s);
        QTRY_VERIFY(iwd->busyPath().isEmpty());
        iwd->connectHidden(u"Nope"_s);
        QTRY_VERIFY(iwd->lastError().contains(u"not found"_s));
        iwd->clearError();
    }

    void disconnect()
    {
        iwd->disconnectNetwork();
        QTRY_COMPARE(iwd->state(), u"disconnected"_s);
        QTRY_VERIFY(!net(u"Secret"_s).connected);
    }

    // ---- 802.1X: KAuth helper (root, polkit) writes the profile, mock iwd picks it up
    QString profile(const QString &file)
    {
        QDBusMessage m = QDBusMessage::createMethodCall(u"net.connman.iwd"_s, u"/"_s, u"test.iwd.Mock"_s, u"GetProfile"_s);
        m.setArguments({file});
        const QDBusMessage reply = QDBusConnection::systemBus().call(m);
        return reply.type() == QDBusMessage::ReplyMessage ? reply.arguments().value(0).toString() : QString();
    }

    void enterpriseAskCredentialsAtConnect()
    {
        const QString path = net(u"Eduroam"_s).path;
        QVERIFY(!path.isEmpty());
        const QVariantMap settings{{u"method"_s, u"PEAP"_s}, {u"phase2"_s, u"MSCHAPV2"_s},
                                   {u"caMode"_s, u"system"_s}, {u"domainMask"_s, u"radius.example.ac.uk"_s}};
        QVERIFY(iwd->validateEnterprise(path, settings).isEmpty());
        iwd->saveEnterprise(path, settings);
        QCOMPARE(iwd->provisioningPath(), path);
        // helper writes the file -> iwd creates the KnownNetwork -> applet connects -> iwd asks for user + password
        QTRY_VERIFY_WITH_TIMEOUT(iwd->pendingPassphrasePath() == path, 15000);
        QVERIFY2(iwd->lastError().isEmpty(), qPrintable(iwd->lastError()));
        QCOMPARE(iwd->pendingRequestKind(), u"userpass"_s);
        QVERIFY(iwd->provisioningPath().isEmpty());
        QVERIFY(!net(u"Eduroam"_s).knownPath.isEmpty());
        iwd->provideCredentials(u"alice@example.ac.uk"_s, u"wonderland"_s);
        QTRY_COMPARE(iwd->state(), u"connected"_s);
        QCOMPARE(iwd->connectedName(), u"Eduroam"_s);

        const QString f = profile(u"Eduroam.8021x"_s);
        QVERIFY2(f.contains(u"EAP-Method=PEAP\n"_s), qPrintable(f));
        QVERIFY(f.contains(u"EAP-PEAP-CACert=/etc/ssl/certs/ca-certificates.crt\n"_s));
        QVERIFY(f.contains(u"EAP-PEAP-ServerDomainMask=radius.example.ac.uk\n"_s));
        QVERIFY(!f.contains(u"Phase2-Identity"_s));
        QVERIFY(!f.contains(u"Phase2-Password"_s));
    }

    void enterpriseWrongCredentials()
    {
        iwd->disconnectNetwork();
        QTRY_COMPARE(iwd->state(), u"disconnected"_s);
        iwd->connectNetwork(net(u"Eduroam"_s).path);
        QTRY_COMPARE(iwd->pendingRequestKind(), u"userpass"_s);
        iwd->provideCredentials(u"alice@example.ac.uk"_s, u"rabbit"_s);
        QTRY_VERIFY(!iwd->lastError().isEmpty());
        QCOMPARE(iwd->state(), u"disconnected"_s);
        iwd->clearError();
    }

    void enterprisePasswordOnlyAndEdit()
    {
        // Editing a known network: the file is replaced and the applet reconnects directly.
        const QString path = net(u"Eduroam"_s).path;
        iwd->saveEnterprise(path, {{u"method"_s, u"PEAP"_s}, {u"phase2"_s, u"MSCHAPV2"_s}, {u"identity"_s, u"alice@example.ac.uk"_s},
                                   {u"caMode"_s, u"system"_s}, {u"domainMask"_s, u"*.example.ac.uk"_s}});
        QTRY_VERIFY_WITH_TIMEOUT(iwd->pendingPassphrasePath() == path, 15000);
        QCOMPARE(iwd->pendingRequestKind(), u"password"_s);
        QCOMPARE(iwd->pendingUser(), u"alice@example.ac.uk"_s);
        iwd->provideCredentials(QString(), u"wonderland"_s);
        QTRY_COMPARE(iwd->state(), u"connected"_s);
        const QString f = profile(u"Eduroam.8021x"_s);
        QVERIFY(f.contains(u"EAP-Identity=anonymous@example.ac.uk\n"_s));
        QVERIFY(f.contains(u"EAP-PEAP-Phase2-Identity=alice@example.ac.uk\n"_s));
    }

    void enterpriseSavedCredentialsEmbeddedCa()
    {
        iwd->forget(net(u"Eduroam"_s).path); // iwd deletes the profile
        QTRY_VERIFY(net(u"Eduroam"_s).knownPath.isEmpty());
        QTRY_VERIFY(profile(u"Eduroam.8021x"_s).isEmpty());
        QTRY_COMPARE(iwd->state(), u"disconnected"_s);

        const QVariantMap ca = iwd->readCertificate(QUrl::fromLocalFile(QFINDTESTDATA("data/test-ca.der")));
        QVERIFY(!ca.value(u"pem"_s).toString().isEmpty());
        QSignalSpy prompts(iwd, &IwdManager::pendingPassphraseChanged);
        iwd->saveEnterprise(net(u"Eduroam"_s).path,
                            {{u"method"_s, u"TTLS"_s}, {u"phase2"_s, u"Tunneled-PAP"_s}, {u"identity"_s, u"alice@example.ac.uk"_s},
                             {u"password"_s, u"wonderland"_s}, {u"caMode"_s, u"pem"_s}, {u"caPem"_s, ca.value(u"pem"_s)}});
        QTRY_VERIFY_WITH_TIMEOUT(iwd->state() == u"connected"_s, 15000);
        QCOMPARE(prompts.count(), 0); // nothing asked
        const QString f = profile(u"Eduroam.8021x"_s);
        QVERIFY(f.contains(u"EAP-TTLS-CACert=embed:ca_cert\n"_s));
        QVERIFY(f.contains(u"[@pem@ca_cert]\n-----BEGIN CERTIFICATE-----"_s));
        QVERIFY(f.contains(u"EAP-TTLS-Phase2-Password=wonderland\n"_s));
    }

    void enterpriseInvalidRejectedByApplet()
    {
        iwd->saveEnterprise(net(u"Eduroam"_s).path, {{u"method"_s, u"PEAP"_s}, {u"phase2"_s, u"MSCHAPV2"_s},
                                                     {u"password"_s, u"x\nEAP-Method=TLS"_s}, {u"caMode"_s, u"none"_s}});
        QVERIFY(iwd->lastError().contains(u"control characters"_s));
        QVERIFY(iwd->provisioningPath().isEmpty());
        iwd->clearError();
    }

    void enterpriseInvalidRejectedByHelper()
    {
        // Bypass the applet: the root helper must validate on its own.
        KAuth::Action action(u"org.iwdnetworkd.provision.write"_s);
        action.setHelperId(u"org.iwdnetworkd.provision"_s);
        action.setArguments({{u"ssid"_s, u"../../etc/evil"_s}, {u"method"_s, u"PEAP"_s}, {u"phase2"_s, u"MSCHAPV2"_s},
                             {u"identity"_s, u"a\n[Security]"_s}, {u"caMode"_s, u"none"_s}});
        KAuth::ExecuteJob *job = action.execute();
        QVERIFY(!job->exec());
        QVERIFY2(job->errorText().contains(u"control characters"_s), qPrintable(job->errorText()));
        QVERIFY(!QFile::exists(u"/etc/evil.8021x"_s));
        // a valid profile for an SSID with '/' lands inside /var/lib/iwd under iwd's hex name
        action.setArguments({{u"ssid"_s, u"../x"_s}, {u"method"_s, u"PEAP"_s}, {u"phase2"_s, u"MSCHAPV2"_s}, {u"caMode"_s, u"none"_s}});
        KAuth::ExecuteJob *ok = action.execute();
        QVERIFY2(ok->exec(), qPrintable(ok->errorText()));
        QCOMPARE(ok->data().value(u"path"_s).toString(), u"/var/lib/iwd/=2e2e2f78.8021x"_s);
        QVERIFY(profile(u"=2e2e2f78.8021x"_s).contains(u"EAP-Method=PEAP"_s));
    }

    void enterpriseForget()
    {
        iwd->forget(net(u"Eduroam"_s).path);
        QTRY_VERIFY(profile(u"Eduroam.8021x"_s).isEmpty());
        QTRY_COMPARE(iwd->state(), u"disconnected"_s);
    }

    void radioOffOn()
    {
        iwd->setWifiEnabled(false);
        QTRY_VERIFY(!iwd->wifiEnabled());
        QTRY_COMPARE(iwd->networks()->rowCount(), 0);
        QCOMPARE(iwd->state(), u"off"_s);
        QVERIFY(iwd->hasDevice()); // device object stays, station goes
        iwd->setWifiEnabled(true);
        QTRY_VERIFY(iwd->wifiEnabled());
        QTRY_COMPARE(iwd->networks()->rowCount(), 2);
        QCOMPARE(iwd->state(), u"disconnected"_s);
    }

    void serviceRestart()
    {
        QSignalSpy avail(iwd, &IwdManager::availableChanged);
        QDBusConnection::systemBus().call(QDBusMessage::createMethodCall(u"net.connman.iwd"_s, u"/"_s, u"test.iwd.Mock"_s, u"Restart"_s));
        QTRY_VERIFY(!iwd->available());
        QCOMPARE(iwd->networks()->rowCount(), 0);
        QCOMPARE(iwd->state(), u"unavailable"_s);
        QTRY_VERIFY_WITH_TIMEOUT(iwd->available(), 5000);
        QTRY_COMPARE(iwd->networks()->rowCount(), 2);
        // agent re-registered: a passphrase prompt still reaches us
        const QString path = net(u"HomeNet"_s).path;
        iwd->connectNetwork(path);
        QTRY_COMPARE(iwd->pendingPassphrasePath(), path);
        iwd->providePassphrase(u"correct horse"_s);
        QTRY_COMPARE(iwd->state(), u"connected"_s);
    }

    // ---- systemd-networkd ----------------------------------------------------
    void networkdLinks()
    {
        QTRY_VERIFY(nd->links()->rowCount() >= 2);
        QStringList names;
        for (const LinkItem &l : nd->links()->links())
            names << l.name;
        QVERIFY2(names.contains(u"dummy0"_s) && names.contains(u"wlan0"_s), qPrintable(names.join(u',')));
        QVERIFY(!names.contains(u"lo"_s));
        QVERIFY(!names.contains(u"veth-test"_s)); // unmanaged hidden by default

        const QVariantMap d = nd->linkFor(u"dummy0"_s);
        QCOMPARE(d.value(u"operState"_s).toString(), u"routable"_s);
        QCOMPARE(d.value(u"adminState"_s).toString(), u"configured"_s);
        const QStringList addrs = d.value(u"addresses"_s).toStringList();
        QCOMPARE(addrs.value(0), u"192.168.50.10/24 (static)"_s);
        QVERIFY(addrs.contains(u"fd00:50::10/64 (static)"_s));
        QVERIFY(addrs.last().startsWith(u"fe80"_s)); // link-local sorted last
        QCOMPARE(d.value(u"gateways"_s).toStringList(), QStringList{u"192.168.50.1"_s});
        QCOMPARE(d.value(u"dns"_s).toStringList(), QStringList{u"192.168.50.1"_s});
        QCOMPARE(d.value(u"networkFile"_s).toString(), u"/etc/systemd/network/20-dummy.network"_s);
        QVERIFY(!nd->wiredConnected()); // dummy0 is virtual (Kind=dummy); wlan0 here is a dummy too
        QTRY_COMPARE(nd->operationalState(), u"routable"_s);
        QVERIFY(nd->revision() > 0);
        QCOMPARE(nd->addressesFor(u"wlan0"_s).value(0), u"10.77.0.23/24 (static)"_s);
    }

    void networkdShowUnmanaged()
    {
        nd->setShowUnmanaged(true);
        QTRY_VERIFY(std::any_of(nd->links()->links().cbegin(), nd->links()->links().cend(),
                                [](const LinkItem &l) { return l.name == u"veth-test"_s; }));
        nd->setShowUnmanaged(false);
        QTRY_VERIFY(std::none_of(nd->links()->links().cbegin(), nd->links()->links().cend(),
                                 [](const LinkItem &l) { return l.name == u"veth-test"_s; }));
    }

    void networkdOldDescribeFormat()
    {
        // networkd < 254 has no "*String" fields, only byte arrays.
        const QByteArray json = R"({"Interfaces":[{"Index":7,"Name":"enp1s0","Type":"ether","SetupState":"configured",
            "OperationalState":"routable","HardwareAddress":[2,0,0,0,0,10],
            "Addresses":[{"Family":2,"Address":[10,0,0,5],"PrefixLength":24,"ConfigSource":"DHCPv4","ScopeString":"global"},
                         {"Family":10,"Address":[32,1,13,184,0,0,0,0,0,0,0,0,0,0,0,1],"PrefixLength":64,"ConfigSource":"DHCPv6"}],
            "Routes":[{"Family":2,"Destination":[0,0,0,0],"DestinationPrefixLength":0,"Table":254,"Gateway":[10,0,0,1]}],
            "DNS":[{"Family":2,"Address":[1,1,1,1]}]}]})";
        const auto links = NetworkdManager::parseDescribe(json, false);
        QCOMPARE(links.size(), 1);
        const LinkItem &l = links.first();
        QCOMPARE(l.adminState, u"configured"_s);
        QCOMPARE(l.addresses, (QStringList{u"10.0.0.5/24 (DHCPv4)"_s, u"2001:db8::1/64 (DHCPv6)"_s}));
        QCOMPARE(l.gateways, QStringList{u"10.0.0.1"_s});
        QCOMPARE(l.dns, QStringList{u"1.1.1.1"_s});
        QCOMPARE(l.hwAddress, u"02:00:00:00:00:0a"_s);
        QVERIFY(NetworkdManager::countsAsWired(l)); // physical NIC, routable
        LinkItem veth = l;
        veth.kind = u"veth"_s;
        QVERIFY(!NetworkdManager::countsAsWired(veth));
        LinkItem unplugged = l;
        unplugged.operState = u"no-carrier"_s;
        QVERIFY(!NetworkdManager::countsAsWired(unplugged));
    }

    void networkdLiveUpdate()
    {
        // Pull the "cable": state change must arrive via PropertiesChanged without a manual refresh.
        QVERIFY(QProcess::execute(u"sudo"_s, {u"-n"_s, u"ip"_s, u"link"_s, u"set"_s, u"dummy0"_s, u"down"_s}) == 0);
        QTRY_VERIFY_WITH_TIMEOUT(nd->linkFor(u"dummy0"_s).value(u"operState"_s).toString() == u"off"_s, 5000);
        QVERIFY(!nd->wiredConnected());
        QVERIFY(QProcess::execute(u"sudo"_s, {u"-n"_s, u"ip"_s, u"link"_s, u"set"_s, u"dummy0"_s, u"up"_s}) == 0);
        QTRY_VERIFY_WITH_TIMEOUT(nd->linkFor(u"dummy0"_s).value(u"operState"_s).toString() == u"routable"_s, 8000);
    }

    void networkdRenewNeedsAuth()
    {
        // No polkit agent here, so this must fail cleanly with a message rather than hang.
        nd->renew(nd->linkFor(u"dummy0"_s).value(u"ifindex"_s).toInt());
        QTRY_VERIFY_WITH_TIMEOUT(!nd->lastError().isEmpty(), 10000);
        qInfo() << "renew error:" << nd->lastError();
    }

    // ---- IP settings (KAuth helper writes /etc/systemd/network) ----------

    bool saveAndWait(const QVariantMap &settings, const QString &ifname)
    {
        QSignalSpy done(nd, &NetworkdManager::ipSettingsDone);
        nd->saveIpSettings(settings, ifname);
        return done.wait(30000) && done.first().first().toBool();
    }

    void ipSettingsWifiSaveAndReset()
    {
        nd->clearError();
        const QString ssid = u"Café 6G"_s;
        QVariantMap m = nd->ipSettings(u"wifi"_s, ssid);
        QCOMPARE(m.value(u"custom"_s).toBool(), false);
        m[u"ipv4"_s] = u"dhcp"_s;
        m[u"domains"_s] = u"corp.example ~internal"_s; // typed text, as from the form
        m[u"ntp"_s] = u"time.example.org"_s;
        m[u"useTimezone"_s] = false;
        QVERIFY2(saveAndWait(m, QString()), qPrintable(nd->lastError()));

        NetworkProfile p;
        p.ssid = ssid;
        QFile f(u"/etc/systemd/network/"_s + p.fileName());
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray text = f.readAll();
        QVERIFY(text.contains("SSID=Café?6G"));
        QVERIFY(text.contains("Domains=corp.example ~internal"));
        QVERIFY(text.contains("UseTimezone=no"));
        QCOMPARE(QFileInfo(f).permissions() & QFileDevice::ReadOther, QFileDevice::ReadOther);

        const QVariantMap back = nd->ipSettings(u"wifi"_s, ssid);
        QVERIFY(back.value(u"custom"_s).toBool());
        QCOMPARE(back.value(u"domains"_s).toStringList(), QStringList({u"corp.example"_s, u"~internal"_s}));
        QCOMPARE(back.value(u"ntp"_s).toStringList(), QStringList{u"time.example.org"_s});

        QSignalSpy done(nd, &NetworkdManager::ipSettingsDone);
        nd->resetIpSettings(u"wifi"_s, ssid, QString());
        QVERIFY(done.wait(30000) && done.first().first().toBool());
        QVERIFY(!QFile::exists(f.fileName()));
        QVERIFY(!nd->ipSettings(u"wifi"_s, ssid).value(u"custom"_s).toBool());
    }

    void ipSettingsInvalidRejectedByHelper()
    {
        // The helper validates on its own: a caller bypassing the applet cannot
        // smuggle lines or paths into /etc/systemd/network.
        for (const QVariantMap &bad : {
                 QVariantMap{{u"target"_s, u"wifi"_s}, {u"ssid"_s, u"x"_s}, {u"dns"_s, QStringList{u"1.1.1.1\n[Match]"_s}}},
                 QVariantMap{{u"target"_s, u"wifi"_s}, {u"ssid"_s, u"x"_s}, {u"ifname"_s, u"wlan0; reboot"_s}},
                 QVariantMap{{u"target"_s, u"../../etc"_s}},
             }) {
            KAuth::Action action(u"org.iwdnetworkd.provision.writenetwork"_s);
            action.setHelperId(u"org.iwdnetworkd.provision"_s);
            action.setArguments(bad);
            KAuth::ExecuteJob *job = action.execute();
            QVERIFY(!job->exec());
            qInfo() << "helper refused:" << job->errorText();
        }
        QVERIFY(QDir(u"/etc/systemd/network"_s).entryList({u"24-wireless-*"_s}).isEmpty());
    }

    void ipSettingsWiredDhcpEndToEnd()
    {
        // run-tests.sh: veth entest0 <-> dhcpsrv0, where networkd's DHCP server
        // sends DNS 10.88.0.53, NTP 10.88.0.123 and domain corp.example.
        // Without our file entest0 matches nothing; saving the defaults for
        // "wired" (Name=en*) must bring it up with everything the server sent.
        QVariantMap m = nd->ipSettings(u"wired"_s, QString());
        QVERIFY(m.value(u"useDomains"_s).toBool() && m.value(u"useNtp"_s).toBool());
        QVERIFY2(saveAndWait(m, u"entest0"_s), qPrintable(nd->lastError()));
        QVERIFY(QFile::exists(u"/etc/systemd/network/19-wired.network"_s));
        QTRY_VERIFY_WITH_TIMEOUT(nd->linkFor(u"entest0"_s).value(u"domains"_s).toStringList().contains(u"corp.example"_s), 30000);
        const QVariantMap l = nd->linkFor(u"entest0"_s);
        qInfo() << "entest0:" << l;
        QVERIFY(l.value(u"ntp"_s).toStringList().contains(u"10.88.0.123"_s));
        QVERIFY(l.value(u"dns"_s).toStringList().contains(u"10.88.0.53"_s));
        QVERIFY(l.value(u"addresses"_s).toStringList().value(0).startsWith(u"10.88.0."_s));
        QCOMPARE(l.value(u"networkFile"_s).toString(), u"/etc/systemd/network/19-wired.network"_s);

        // Without search domains from DHCP.
        m[u"useDomains"_s] = false;
        QVERIFY2(saveAndWait(m, u"entest0"_s), qPrintable(nd->lastError()));
        // Reconfiguring drops the lease first: wait for the new one.
        auto renewed = [this] {
            const QVariantMap l = nd->linkFor(u"entest0"_s);
            return l.value(u"ntp"_s).toStringList().contains(u"10.88.0.123"_s)
                && l.value(u"dns"_s).toStringList().contains(u"10.88.0.53"_s)
                && !l.value(u"domains"_s).toStringList().contains(u"corp.example"_s);
        };
        QTRY_VERIFY_WITH_TIMEOUT(renewed(), 30000);

        QSignalSpy done(nd, &NetworkdManager::ipSettingsDone);
        nd->resetIpSettings(u"wired"_s, QString(), u"entest0"_s);
        QVERIFY(done.wait(30000) && done.first().first().toBool());
        QVERIFY(!QFile::exists(u"/etc/systemd/network/19-wired.network"_s));
    }
};

QTEST_GUILESS_MAIN(BackendTest)
#include "backendtest.moc"
