// Unit tests for the 802.1X provisioning file generator and its validation
// (the same code runs in the root helper).
#include <QTest>

#include "enterpriseprofile.h"
#include "iwdmanager.h"

using namespace Qt::StringLiterals;

class EnterpriseProfileTest : public QObject
{
    Q_OBJECT

    static QString fixture(const char *name) { return QFINDTESTDATA(QLatin1String("data/") + QLatin1String(name)); }
    static QString pem()
    {
        QFile f(fixture("test-ca.pem"));
        if (!f.open(QIODevice::ReadOnly))
            return {};
        return QString::fromLatin1(f.readAll());
    }
    static EnterpriseProfile peap()
    {
        EnterpriseProfile p;
        p.ssid = u"eduroam"_s;
        p.identity = u"alice@example.ac.uk"_s;
        p.password = u"wonderland"_s;
        p.domainMask = u"radius.example.ac.uk"_s;
        return p;
    }

private Q_SLOTS:
    void peapSystemCa()
    {
        const EnterpriseProfile p = peap();
        QVERIFY2(p.validate().isEmpty(), qPrintable(p.validate()));
        const QString f = QString::fromUtf8(p.toIwdFile());
        QVERIFY(f.contains(u"[Security]\nEAP-Method=PEAP\n"_s));
        QVERIFY(f.contains(u"EAP-Identity=anonymous@example.ac.uk\n"_s)); // outer identity hides the user
        QVERIFY(f.contains(u"EAP-PEAP-CACert="_s + EnterpriseProfile::systemCaBundle() + u'\n'));
        QVERIFY(f.contains(u"EAP-PEAP-ServerDomainMask=radius.example.ac.uk\n"_s));
        QVERIFY(f.contains(u"EAP-PEAP-Phase2-Method=MSCHAPV2\n"_s));
        QVERIFY(f.contains(u"EAP-PEAP-Phase2-Identity=alice@example.ac.uk\n"_s));
        QVERIFY(f.contains(u"EAP-PEAP-Phase2-Password=wonderland\n"_s));
        QVERIFY(f.contains(u"[Settings]\nAutoConnect=true\n"_s));
        QVERIFY(!f.contains(u"@pem@"_s));
    }

    void ttlsEmbeddedPem()
    {
        EnterpriseProfile p = peap();
        p.method = u"TTLS"_s;
        p.phase2 = u"Tunneled-PAP"_s;
        p.caMode = u"pem"_s;
        p.caPem = pem();
        p.domainMask.clear(); // optional with a specific CA
        p.anonymousIdentity = u"guest@example.ac.uk"_s;
        p.password.clear(); // asked at connect time
        p.autoConnect = false;
        QVERIFY2(p.validate().isEmpty(), qPrintable(p.validate()));
        const QString f = QString::fromUtf8(p.toIwdFile());
        QVERIFY(f.contains(u"EAP-Method=TTLS\n"_s));
        QVERIFY(f.contains(u"EAP-Identity=guest@example.ac.uk\n"_s));
        QVERIFY(f.contains(u"EAP-TTLS-CACert=embed:ca_cert\n"_s));
        QVERIFY(f.contains(u"EAP-TTLS-Phase2-Method=Tunneled-PAP\n"_s));
        QVERIFY(!f.contains(u"Password"_s));
        QVERIFY(!f.contains(u"ServerDomainMask"_s));
        QVERIFY(f.contains(u"AutoConnect=false\n"_s));
        // PEM group last, payload verbatim, file ends with a newline
        QVERIFY(f.contains(u"\n[@pem@ca_cert]\n-----BEGIN CERTIFICATE-----\n"_s));
        QVERIFY(f.endsWith(u"-----END CERTIFICATE-----\n"_s));
    }

    void askEverythingAtConnect()
    {
        EnterpriseProfile p = peap();
        p.identity.clear();
        p.password.clear();
        QVERIFY(p.validate().isEmpty());
        const QString f = QString::fromUtf8(p.toIwdFile());
        QVERIFY(!f.contains(u"EAP-Identity"_s)); // nothing to derive it from
        QVERIFY(!f.contains(u"Phase2-Identity"_s));
        QVERIFY(!f.contains(u"Phase2-Password"_s));
    }

    void outerIdentity()
    {
        EnterpriseProfile p;
        p.identity = u"bob"_s;
        QCOMPARE(p.outerIdentity(), u"bob"_s);
        p.identity = u"bob@uni.example"_s;
        QCOMPARE(p.outerIdentity(), u"anonymous@uni.example"_s);
        p.anonymousIdentity = u"x@y"_s;
        QCOMPARE(p.outerIdentity(), u"x@y"_s);
    }

    void rejects_data()
    {
        QTest::addColumn<QString>("field");
        QTest::addColumn<QString>("value");
        QTest::addColumn<QString>("message");
        QTest::newRow("newline in password") << u"password"_s << u"x\nEAP-Method=TLS"_s << u"control characters"_s;
        QTest::newRow("newline in identity") << u"identity"_s << u"a\n[Settings]"_s << u"control characters"_s;
        QTest::newRow("CR in anonymous id") << u"anonymousIdentity"_s << u"a\rb"_s << u"control characters"_s;
        QTest::newRow("bad domain") << u"domainMask"_s << u"radius example"_s << u"server domain"_s;
        QTest::newRow("system CA, no domain") << u"domainMask"_s << QString() << u"server domain is required"_s;
        QTest::newRow("bad method") << u"method"_s << u"TLS"_s << u"Unsupported EAP method"_s;
        QTest::newRow("bad phase2") << u"phase2"_s << u"Tunneled-PAP"_s << u"not a valid inner method"_s; // PEAP
        QTest::newRow("empty ssid") << u"ssid"_s << QString() << u"1 to 32 bytes"_s;
        QTest::newRow("long ssid") << u"ssid"_s << QString(33, u'x') << u"1 to 32 bytes"_s;
        QTest::newRow("bad ca mode") << u"caMode"_s << u"file"_s << u"Unknown certificate option"_s;
        QTest::newRow("pem garbage") << u"caMode=pem;caPem"_s << u"hello"_s << u"PEM certificates"_s;
        QTest::newRow("pem private key") << u"caMode=pem;caPem"_s
                                         << u"-----BEGIN PRIVATE KEY-----\nAAAA\n-----END PRIVATE KEY-----\n"_s << u"PEM certificates"_s;
        QTest::newRow("pem + injected group") << u"caMode=pem;caPem"_s << pem() + u"[Security]\nEAP-Method=TLS\n"_s << u"PEM certificates"_s;
        QTest::newRow("spaces around user") << u"identity"_s << u" alice"_s << u"leading or trailing"_s;
    }

    void rejects()
    {
        QFETCH(QString, field);
        QFETCH(QString, value);
        QFETCH(QString, message);
        QVariantMap m = peap().toVariantMap();
        if (field.startsWith(u"caMode=pem;"_s)) {
            m[u"caMode"_s] = u"pem"_s;
            field = field.mid(11);
        }
        m[field] = value;
        const QString err = EnterpriseProfile::fromVariantMap(m).validate();
        QVERIFY2(err.contains(message), qPrintable(err));
    }

    void fileNames()
    {
        QCOMPARE(EnterpriseProfile::iwdFileName(u"eduroam"_s, u"8021x"_s), u"eduroam.8021x"_s);
        QCOMPARE(EnterpriseProfile::iwdFileName(u"Uni Staff-5_G"_s, u"8021x"_s), u"Uni Staff-5_G.8021x"_s);
        QCOMPARE(EnterpriseProfile::iwdFileName(u"Café"_s, u"8021x"_s), u"=436166c3a9.8021x"_s);
        QCOMPARE(EnterpriseProfile::iwdFileName(u"a/b"_s, u"psk"_s), u"=612f62.psk"_s); // no path traversal
        QCOMPARE(EnterpriseProfile::iwdFileName(u".."_s, u"8021x"_s), u"=2e2e.8021x"_s);
    }

    void readCertificatePemAndDer()
    {
        IwdManager m;
        const QVariantMap a = m.readCertificate(QUrl::fromLocalFile(fixture("test-ca.pem")));
        QVERIFY2(a.value(u"error"_s).toString().isEmpty(), qPrintable(a.value(u"error"_s).toString()));
        QCOMPARE(a.value(u"summary"_s).toString(), u"Test Eduroam CA"_s);
        const QVariantMap b = m.readCertificate(QUrl::fromLocalFile(fixture("test-ca.der")));
        QCOMPARE(b.value(u"pem"_s).toString(), a.value(u"pem"_s).toString()); // DER converted to the same PEM
        EnterpriseProfile p = peap();
        p.caMode = u"pem"_s;
        p.caPem = b.value(u"pem"_s).toString();
        QVERIFY(p.validate().isEmpty());
        const QVariantMap c = m.readCertificate(QUrl::fromLocalFile(fixture("../enterpriseprofiletest.cpp")));
        QVERIFY(c.value(u"error"_s).toString().contains(u"not a PEM or DER"_s));
    }
};

QTEST_GUILESS_MAIN(EnterpriseProfileTest)
#include "enterpriseprofiletest.moc"
