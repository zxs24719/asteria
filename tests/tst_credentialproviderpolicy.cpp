#include "CredentialProviderPolicy.h"

#include <QtTest>

class CredentialProviderPolicyTest final : public QObject
{
    Q_OBJECT

private slots:
    void nonSecretServicePlatformMustAskOnFirstRun()
    {
        QVERIFY(Asteria::requiresFirstRunCredentialProviderChoice(false, false));
    }

    void previouslySavedChoiceDoesNotAskAgain()
    {
        QVERIFY(!Asteria::requiresFirstRunCredentialProviderChoice(true, false));
    }

    void desktopSecretServiceKeepsDocumentedDefault()
    {
        QVERIFY(!Asteria::requiresFirstRunCredentialProviderChoice(false, true));
    }

    void explicitDoNotSaveChoiceCountsAsAChoice()
    {
        QVERIFY(!Asteria::requiresFirstRunCredentialProviderChoice(true, false));
    }
};

QTEST_GUILESS_MAIN(CredentialProviderPolicyTest)
#include "tst_credentialproviderpolicy.moc"
