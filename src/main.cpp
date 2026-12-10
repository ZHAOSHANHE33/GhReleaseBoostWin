#include "MainWindow.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QTimer>

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("GhReleaseBoost"));
    QApplication::setApplicationVersion(QStringLiteral(APP_VERSION));
    QApplication::setOrganizationName(QStringLiteral("WhaleLabs"));

    gb::MainWindow window;
    window.show();

    // 支持命令行传入链接（右键“用 GhReleaseBoost 打开”或脚本调用）
    const QStringList args = app.arguments();
    if (args.size() > 1) {
        const QString link = args.at(1);
        if (link.startsWith(QStringLiteral("http")) || link.contains(QStringLiteral("github.com")))
            window.handleSharedLink(link);
    }

    return app.exec();
}
