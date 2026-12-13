// Stand-alone window that loads the applet's FullRepresentation with the real
// backend, for screenshots and click-through testing without plasmashell.
#include <KLocalizedQmlContext>
#include <QGuiApplication>
#include <QQmlApplicationEngine>

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    QQmlApplicationEngine engine;
    KLocalization::setupLocalizedContext(&engine);
    engine.load(QUrl::fromLocalFile(QStringLiteral(UI_HARNESS_QML)));
    return engine.rootObjects().isEmpty() ? 1 : app.exec();
}
