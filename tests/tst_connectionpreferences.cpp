#include "ConnectionPreferences.h"

#include <QTemporaryDir>
#include <QtTest>

class ConnectionPreferencesTest final : public QObject
{
    Q_OBJECT

private slots:
    void automaticReconnectDefaultsToEnabled()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QSettings settings(directory.filePath(QStringLiteral("preferences.ini")),
                           QSettings::IniFormat);

        QVERIFY(!settings.contains(QString::fromLatin1(Asteria::AutomaticReconnectSettingsKey)));
        QVERIFY(Asteria::automaticReconnectEnabled(settings));
    }

    void automaticReconnectPreferencePersists()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("preferences.ini"));

        {
            QSettings settings(path, QSettings::IniFormat);
            Asteria::storeAutomaticReconnectPreference(settings, false);
            settings.sync();
            QCOMPARE(settings.status(), QSettings::NoError);
        }

        QSettings reopened(path, QSettings::IniFormat);
        QVERIFY(!Asteria::automaticReconnectEnabled(reopened));
        Asteria::storeAutomaticReconnectPreference(reopened, true);
        reopened.sync();

        QSettings finalSettings(path, QSettings::IniFormat);
        QVERIFY(Asteria::automaticReconnectEnabled(finalSettings));
    }
};

QTEST_GUILESS_MAIN(ConnectionPreferencesTest)
#include "tst_connectionpreferences.moc"
