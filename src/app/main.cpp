// SPDX-License-Identifier: Apache-2.0
#include "AppController.hpp"

#include <QGuiApplication>
#include <QFontDatabase>
#include <QQmlContext>
#include <QQmlApplicationEngine>
#include <QQuickStyle>

int main(int argc, char* argv[]) {
  QGuiApplication app(argc, argv);
  QGuiApplication::setApplicationName("shDigi");
  QGuiApplication::setOrganizationName("AA5SH");
  QQuickStyle::setStyle(QStringLiteral("Fusion"));

  QQmlApplicationEngine engine;
  AppController controller;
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
