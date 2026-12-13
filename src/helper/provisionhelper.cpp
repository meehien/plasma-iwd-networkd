// Root helper (KAuth/polkit) that writes iwd 802.1X provisioning files.
// Takes structured fields only, validates them with EnterpriseProfile and
// generates the file itself; it never writes caller-supplied file content.
#include <KAuth/ActionReply>
#include <KAuth/HelperSupport>

#include <QDir>
#include <QSaveFile>

#include <sys/stat.h>

#include "enterpriseprofile.h"

static const QString StorageDir = QStringLiteral("/var/lib/iwd");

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

private:
    static KAuth::ActionReply fail(const QString &message)
    {
        KAuth::ActionReply reply = KAuth::ActionReply::HelperErrorReply();
        reply.setErrorDescription(message);
        return reply;
    }
};

KAUTH_HELPER_MAIN("org.iwdnetworkd.provision", ProvisionHelper)

#include "provisionhelper.moc"
