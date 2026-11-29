#include "ChatController.h"

#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("Asteria XMPP"));
    QGuiApplication::setOrganizationName(QStringLiteral("Asteria Project"));
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    ChatController controller;
    QQmlApplicationEngine engine;
    controller.setQmlEngine(&engine);
    engine.rootContext()->setContextProperty(QStringLiteral("chat"), &controller);
    engine.loadFromModule(QStringLiteral("Asteria"), QStringLiteral("Main"));
    if (engine.rootObjects().isEmpty())
        return 1;

    return app.exec();
}
