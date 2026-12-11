#include "CredentialRequestEpoch.h"

#include <QtTest>

class CredentialRequestEpochTest final : public QObject
{
    Q_OBJECT

private slots:
    void firstRequestIsCurrent()
    {
        Asteria::CredentialRequestEpoch epoch;

        const quint64 request = epoch.begin();

        QVERIFY(request != 0);
        QVERIFY(epoch.isCurrent(request));
    }

    void newerRequestInvalidatesOlderRequest()
    {
        Asteria::CredentialRequestEpoch epoch;

        const quint64 earlier = epoch.begin();
        const quint64 later = epoch.begin();

        QVERIFY(!epoch.isCurrent(earlier));
        QVERIFY(epoch.isCurrent(later));
    }

    void explicitInvalidationDiscardsPendingRequest()
    {
        Asteria::CredentialRequestEpoch epoch;
        const quint64 request = epoch.begin();

        epoch.invalidate();

        QVERIFY(!epoch.isCurrent(request));
    }

    void invalidationWithoutPendingRequestIsSafe()
    {
        Asteria::CredentialRequestEpoch epoch;

        epoch.invalidate();

        QVERIFY(!epoch.isCurrent(0));
        const quint64 request = epoch.begin();
        QVERIFY(epoch.isCurrent(request));
    }

    void zeroIsNeverAValidRequest()
    {
        Asteria::CredentialRequestEpoch epoch;

        QVERIFY(!epoch.isCurrent(0));
    }
};

QTEST_GUILESS_MAIN(CredentialRequestEpochTest)
#include "tst_credentialrequestepoch.moc"
