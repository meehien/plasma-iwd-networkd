// Root helper (KAuth/polkit) that writes iwd 802.1X provisioning files and
// systemd-networkd .network files for the applet's IP settings.
// Takes structured fields only, validates them (EnterpriseProfile,
// NetworkProfile) and generates the files itself; it never writes
// caller-supplied file content or paths.
#include <KAuth/ActionReply>
#include <KAuth/HelperSupport>

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QSaveFile>

#include <sys/stat.h>

#include "enterpriseprofile.h"
#include "networkprofile.h"

static const QString StorageDir = QStringLiteral("/var/lib/iwd");
static const QString NetworkDir = QStringLiteral("/etc/systemd/network");

class ProvisionHelper : public QObject
{
    Q_OBJECT
public Q_SLOTS:
    KAuth::ActionReply write(const QVariantMap &args)
    {
        ::umask(077);
        const EnterpriseProfile profile = EnterpriseProfile::fromVariantMap(args);
        if (const QString err = profile.validate(); !err.isEmpty())
            return fail(err);
        if (!QDir().mkpath(StorageDir))
            return fail(QStringLiteral("Cannot create %1").arg(StorageDir));

        const QString path = StorageDir + QLatin1Char('/') + EnterpriseProfile::iwdFileName(profile.ssid, QStringLiteral("8021x"));
        QSaveFile file(path); // atomic: iwd's directory watch never sees a half-written file
        file.setDirectWriteFallback(false);
        if (!file.open(QIODevice::WriteOnly) || file.write(profile.toIwdFile()) < 0
            || !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) || !file.commit())
            return fail(QStringLiteral("Cannot write %1: %2").arg(path, file.errorString()));

        KAuth::ActionReply reply = KAuth::ActionReply::SuccessReply();
        reply.addData(QStringLiteral("path"), path);
        return reply;
    }

    // IP settings: args are NetworkProfile fields plus "ifname" (the link to
    // reconfigure now, empty if the network is not in use).
    KAuth::ActionReply writenetwork(const QVariantMap &args)
    {
        ::umask(022);
        const NetworkProfile profile = NetworkProfile::fromVariantMap(args);
        if (const QString err = profile.validate(); !err.isEmpty())
            return fail(err);
        const QString ifname = args.value(QStringLiteral("ifname")).toString();
        if (!ifname.isEmpty() && !NetworkProfile::validInterfaceName(ifname))
            return fail(QStringLiteral("Invalid interface name."));
        if (!QDir().mkpath(NetworkDir))
            return fail(QStringLiteral("Cannot create %1").arg(NetworkDir));

        const QString path = NetworkDir + QLatin1Char('/') + profile.fileName();
        QSaveFile file(path);
        file.setDirectWriteFallback(false);
        if (!file.open(QIODevice::WriteOnly) || file.write(profile.toNetworkFile()) < 0
            || !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup | QFileDevice::ReadOther)
            || !file.commit())
            return fail(QStringLiteral("Cannot write %1: %2").arg(path, file.errorString()));
        return apply(path, ifname);
    }

    // Remove the applet's file for this network: the shipped defaults apply again.
    KAuth::ActionReply resetnetwork(const QVariantMap &args)
    {
        NetworkProfile profile;
        profile.target = args.value(QStringLiteral("target")).toString();
        profile.ssid = args.value(QStringLiteral("ssid")).toString();
        if (const QString err = profile.validate(); !err.isEmpty())
            return fail(err);
        const QString ifname = args.value(QStringLiteral("ifname")).toString();
        if (!ifname.isEmpty() && !NetworkProfile::validInterfaceName(ifname))
            return fail(QStringLiteral("Invalid interface name."));
        const QString path = NetworkDir + QLatin1Char('/') + profile.fileName();
        if (QFile::exists(path) && !QFile::remove(path))
            return fail(QStringLiteral("Cannot remove %1").arg(path));
        return apply(path, ifname);
    }

private:
    // Have systemd-networkd re-read its files and, for a link in use, apply
    // them now (renews DHCP).
    static KAuth::ActionReply apply(const QString &path, const QString &ifname)
    {
        QString warning;
        if (QProcess::execute(QStringLiteral("networkctl"), {QStringLiteral("reload")}) != 0)
            warning = QStringLiteral("Saved, but systemd-networkd did not reload. Run: networkctl reload");
        else if (!ifname.isEmpty() && QProcess::execute(QStringLiteral("networkctl"), {QStringLiteral("reconfigure"), ifname}) != 0)
            warning = QStringLiteral("Saved, but %1 was not reconfigured. Run: networkctl reconfigure %1").arg(ifname);
        KAuth::ActionReply reply = KAuth::ActionReply::SuccessReply();
        reply.addData(QStringLiteral("path"), path);
        reply.addData(QStringLiteral("warning"), warning);
        return reply;
    }

    static KAuth::ActionReply fail(const QString &message)
    {
        KAuth::ActionReply reply = KAuth::ActionReply::HelperErrorReply();
        reply.setErrorDescription(message);
        return reply;
    }
};

KAUTH_HELPER_MAIN("org.iwdnetworkd.provision", ProvisionHelper)

#include "provisionhelper.moc"
