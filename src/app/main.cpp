// SPDX-License-Identifier: Apache-2.0
#include "AppController.hpp"

#include <QGuiApplication>
#include <QFontDatabase>
#include <QIcon>
#include <QQmlContext>
#include <QQmlApplicationEngine>
#include <QQuickStyle>

int main(int argc, char* argv[]) {
  QGuiApplication app(argc, argv);
  QGuiApplication::setApplicationName("shDigital");
  QGuiApplication::setOrganizationName("AA5SH");
  QGuiApplication::setWindowIcon(QIcon(QStringLiteral(":/icons/shDigital-256.png")));
  QQuickStyle::setStyle(QStringLiteral("Fusion"));

  QQmlApplicationEngine engine;
  AppController controller;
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
  controller.countries()->updateIfNeeded();
  return app.exec();
}
