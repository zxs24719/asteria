#include "ArchiveAutoFetchPolicy.h"

#include <QtTest>

class ArchiveAutoFetchPolicyTest final : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void requiresConnectedDirectConversationAndMam();
    void skipsBusyOrDateFilteredHistory();
    void fetchesEachPeerOnlyOncePerSession();
    void normalisesResourcesAndResetsForANewSession();
};

void ArchiveAutoFetchPolicyTest::requiresConnectedDirectConversationAndMam()
{
    Asteria::ArchiveAutoFetchPolicy policy;
    const QString peer = QStringLiteral("alice@example.org");

    QVERIFY(!policy.shouldFetch(peer, false, true, true, false, false));
    QVERIFY(!policy.shouldFetch(peer, true, false, true, false, false));
    QVERIFY(!policy.shouldFetch(peer, true, true, false, false, false));
    QVERIFY(policy.shouldFetch(peer, true, true, true, false, false));
}

void ArchiveAutoFetchPolicyTest::skipsBusyOrDateFilteredHistory()
{
    Asteria::ArchiveAutoFetchPolicy policy;
    const QString peer = QStringLiteral("alice@example.org");

    QVERIFY(!policy.shouldFetch(peer, true, true, true, true, false));
    QVERIFY(!policy.shouldFetch(peer, true, true, true, false, true));
    QVERIFY(!policy.shouldFetch(QString(), true, true, true, false, false));
}

void ArchiveAutoFetchPolicyTest::fetchesEachPeerOnlyOncePerSession()
{
    Asteria::ArchiveAutoFetchPolicy policy;
    const QString alice = QStringLiteral("alice@example.org");
    const QString bob = QStringLiteral("bob@example.org");

    QVERIFY(policy.shouldFetch(alice, true, true, true, false, false));
    policy.markAttempted(alice);
    QVERIFY(!policy.shouldFetch(alice, true, true, true, false, false));
    QVERIFY(policy.shouldFetch(bob, true, true, true, false, false));
}

void ArchiveAutoFetchPolicyTest::normalisesResourcesAndResetsForANewSession()
{
    Asteria::ArchiveAutoFetchPolicy policy;
    policy.markAttempted(QStringLiteral("alice@example.org/phone"));

    QVERIFY(!policy.shouldFetch(QStringLiteral("alice@example.org/laptop"),
                                true, true, true, false, false));
    policy.reset();
    QVERIFY(policy.shouldFetch(QStringLiteral("alice@example.org"),
                               true, true, true, false, false));
}

QTEST_GUILESS_MAIN(ArchiveAutoFetchPolicyTest)
#include "tst_archiveautofetchpolicy.moc"
