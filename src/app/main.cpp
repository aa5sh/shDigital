// SPDX-License-Identifier: GPL-3.0-or-later
#include "AppController.hpp"
#ifdef Q_OS_IOS
#include "IosIdleTimer.hpp"
#endif

#include <QGuiApplication>
#include <QFontDatabase>
#include <QIcon>
#include <QQmlContext>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QElapsedTimer>
#include <QDebug>

int main(int argc, char* argv[]) {
  QElapsedTimer startup;
  startup.start();
  QGuiApplication app(argc, argv);
  qInfo() << "Startup: application ready in" << startup.elapsed() << "ms";
  QGuiApplication::setApplicationName("shDigital");
  QGuiApplication::setOrganizationName("AA5SH");
  QGuiApplication::setApplicationVersion(QStringLiteral(SHDIGI_VERSION));
#ifndef Q_OS_MACOS
  // macOS takes the Dock icon from the bundle's shDigital.icns; a window icon
  // would replace it with the square PNG while the app runs.
  QGuiApplication::setWindowIcon(QIcon(QStringLiteral(":/icons/shDigital-256.png")));
#endif
  QQuickStyle::setStyle(QStringLiteral("Fusion"));

  QQmlApplicationEngine engine;
  AppController controller;
#ifdef Q_OS_IOS
  // Keep the screen on while a radio is connected; normal auto-lock otherwise.
  QObject::connect(&controller, &AppController::connectionStateChanged, &controller,
                   [&controller] { shdigi::ios::setIdleTimerDisabled(controller.connected()); });
#endif
  controller.enableLogFiles();
  controller.startClockCheck();
  qInfo() << "Startup: controller ready in" << startup.elapsed() << "ms";
#ifdef Q_OS_IOS
  QObject::connect(&app, &QGuiApplication::applicationStateChanged, &controller,
      [&controller](Qt::ApplicationState state) {
        if (state != Qt::ApplicationActive) {
          controller.haltTx();
          controller.disconnectK4();
        }
      });
#endif
  engine.rootContext()->setContextProperty(QStringLiteral("appController"),
                                           &controller);
  engine.rootContext()->setContextProperty(
      QStringLiteral("fixedFontFamily"),
      QFontDatabase::systemFont(QFontDatabase::FixedFont).family());
  engine.loadFromModule("ShDigi", "Main");
  if (engine.rootObjects().isEmpty()) return 1;
  qInfo() << "Startup: UI loaded in" << startup.elapsed() << "ms";
  if (auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first())) {
    // Let the first frame reach the screen before starting optional networking.
    // Queue back to the GUI thread: frameSwapped can run on the render thread.
    QObject::connect(window, &QQuickWindow::frameSwapped, &controller, [&] {
      qInfo() << "Startup: first frame in" << startup.elapsed() << "ms";
      controller.startBackgroundUpdates();
    }, static_cast<Qt::ConnectionType>(Qt::QueuedConnection | Qt::SingleShotConnection));
  }
  return app.exec();
}
