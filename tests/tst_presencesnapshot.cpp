#include "PresenceSnapshot.h"

#include <QTest>

using Asteria::buildPresenceSnapshot;

class tst_PresenceSnapshot final : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void offlineContactHasNoResources()
    {
        const auto snapshot = buildPresenceSnapshot({});
        QCOMPARE(snapshot.value(QStringLiteral("state")).toString(), QStringLiteral("offline"));
        QCOMPARE(snapshot.value(QStringLiteral("statusText")).toString(), QString());
        QCOMPARE(snapshot.value(QStringLiteral("resourceCount")).toInt(), 0);
        QVERIFY(snapshot.value(QStringLiteral("resources")).toList().isEmpty());
        QVERIFY(snapshot.value(QStringLiteral("resourceSummary")).toString().isEmpty());
    }

    void highestPriorityResourceDefinesAggregatePresence()
    {
        QVariantList resources {
            QVariantMap {
                {QStringLiteral("resource"), QStringLiteral("phone")},
                {QStringLiteral("state"), QStringLiteral("away")},
                {QStringLiteral("displayState"), QStringLiteral("Away")},
                {QStringLiteral("statusText"), QStringLiteral("On the train")},
                {QStringLiteral("priority"), 2}
            },
            QVariantMap {
                {QStringLiteral("resource"), QStringLiteral("desktop")},
                {QStringLiteral("state"), QStringLiteral("dnd")},
                {QStringLiteral("displayState"), QStringLiteral("Do not disturb")},
                {QStringLiteral("statusText"), QStringLiteral("Working")},
                {QStringLiteral("priority"), 10}
            }
        };

        const auto snapshot = buildPresenceSnapshot(resources);
        QCOMPARE(snapshot.value(QStringLiteral("state")).toString(), QStringLiteral("dnd"));
        QCOMPARE(snapshot.value(QStringLiteral("statusText")).toString(), QStringLiteral("Working"));
        QCOMPARE(snapshot.value(QStringLiteral("resourceCount")).toInt(), 2);
        QVERIFY(snapshot.value(QStringLiteral("resourceSummary")).toString()
                    .contains(QStringLiteral("desktop: Do not disturb")));

        const auto ordered = snapshot.value(QStringLiteral("resources")).toList();
        QCOMPARE(ordered.constFirst().toMap().value(QStringLiteral("resource")).toString(),
                 QStringLiteral("desktop"));
        QCOMPARE(ordered.constLast().toMap().value(QStringLiteral("resource")).toString(),
                 QStringLiteral("phone"));
    }

    void equalPriorityResourcesUseDeterministicResourceOrder()
    {
        QVariantList resources {
            QVariantMap {
                {QStringLiteral("resource"), QStringLiteral("zeta")},
                {QStringLiteral("state"), QStringLiteral("away")},
                {QStringLiteral("statusText"), QString()},
                {QStringLiteral("priority"), 5}
            },
            QVariantMap {
                {QStringLiteral("resource"), QStringLiteral("alpha")},
                {QStringLiteral("state"), QStringLiteral("online")},
                {QStringLiteral("statusText"), QString()},
                {QStringLiteral("priority"), 5}
            }
        };

        const auto ordered = buildPresenceSnapshot(resources).value(QStringLiteral("resources")).toList();
        QCOMPARE(ordered.constFirst().toMap().value(QStringLiteral("resource")).toString(),
                 QStringLiteral("alpha"));
    }
};

QTEST_GUILESS_MAIN(tst_PresenceSnapshot)
#include "tst_presencesnapshot.moc"
