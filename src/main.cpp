#include "MainWindow.h"

#include <QApplication>
#include <QIcon>
#include <QSurfaceFormat>

int main(int argc, char *argv[])
{
    QSurfaceFormat format;
    format.setRenderableType(QSurfaceFormat::OpenGL);
    format.setVersion(2, 1);
    format.setProfile(QSurfaceFormat::CompatibilityProfile);
    format.setDepthBufferSize(24);
    format.setSamples(4);
    format.setSwapInterval(1);
    QSurfaceFormat::setDefaultFormat(format);

    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Human Sensing Rada"));
    app.setApplicationDisplayName(QStringLiteral("Human Sensing Rada"));
    app.setDesktopFileName(QStringLiteral("wifi-sensing"));
    app.setWindowIcon(QIcon(QStringLiteral(":/icon.png")));
    MainWindow window;
    window.setWindowIcon(QIcon(QStringLiteral(":/icon.png")));
    window.show();
    return app.exec();
}
