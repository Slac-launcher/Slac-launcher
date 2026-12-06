#include <QApplication>
#include <QCoreApplication>
#include <QFont>
#include <QIcon>
#include <QLibraryInfo>
#include <QTimer>
#include <QTranslator>
#include <QMessageBox>
#include <QStandardPaths>
#include <exception>
#include <fstream>
#include <memory>

#include "Common.h"
#include "MainWindow.h"
#include "QtTranslation.h"
#include "Theme.h"
#include "GameLog.h"
#include "LowPower.h"
#include "launcher.hpp"
#include "translations.hpp"
#include "updater.hpp"
#include "Async.h"

static bool canWrite(const fs::path& dir) {
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) return false;
    const fs::path probe = dir / ".slac-write-test";
    bool ok = false;
    {
        std::ofstream f(probe);
        ok = f.good();
    }
    fs::remove(probe, ec);
    return ok;
}

static fs::path dataRoot() {
    const QString env = qEnvironmentVariable("LAUNCHER_HOME");
    if (!env.isEmpty()) return fs::path(env.toStdWString());
    const fs::path portable = fs::path(QCoreApplication::applicationDirPath().toStdWString()) / "data";
    if (canWrite(portable)) return portable;
    return fs::path(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation).toStdWString());
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QApplication::setApplicationName("Slac Launcher");
    QApplication::setOrganizationName("Slac");
    QApplication::setWindowIcon(QIcon(":/logo.png"));
    QApplication::setFont(QFont("Segoe UI", 10));
    app.setStyleSheet(appStyleSheet());

    try {
        httpInit();
        const fs::path root = dataRoot();
        Launcher launcher(root);
        if (launcher.cfg.lightTheme) {
            g_lightTheme = true;
            applyTheme();
        }

        const fs::path trDir = root / "translations";
        applyCachedTranslation(trDir);
        applyQtTranslation(qs(currentLanguage()));
        MainWindow window(launcher);
        window.show();
        auto updatePower = [] {
            setLauncherLowPower(GameLog::instance().anyRunning() && QGuiApplication::applicationState() != Qt::ApplicationActive);
        };
        QObject::connect(&GameLog::instance(), &GameLog::runningChanged, &app, updatePower);
        QObject::connect(&app, &QGuiApplication::applicationStateChanged, &app, updatePower);
        for (const QString& arg : QCoreApplication::arguments().mid(1))
            if (arg.endsWith(".mrpack", Qt::CaseInsensitive) || arg.endsWith(".zip", Qt::CaseInsensitive) ||
                arg.endsWith(".slacpack", Qt::CaseInsensitive)) {
                QTimer::singleShot(300, &window, [&window, arg] { window.openImport(arg); });
                break;
            }

        auto changed = std::make_shared<bool>(false);
        runAsync(
            &window, [trDir, changed]() { *changed = refreshTranslations(kTranslationsRepo, kTranslationsBranch, trDir); },
            [&window, trDir, changed](const QString&) {
                if (!*changed) return;
                applyCachedTranslation(trDir);
                if (!QApplication::activeModalWidget()) window.retranslate();
            });
        return app.exec();
    } catch (const std::exception& e) {
        QMessageBox::critical(nullptr, "Slac Launcher", qs(e.what()));
        return 1;
    }
}
