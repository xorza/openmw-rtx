#pragma once

#include <QApplication>
#include <QTranslator>

namespace QtUtil {
extern QTranslator AppTranslator;
extern QTranslator ComponentsTranslator;
extern QTranslator QtBaseAppTranslator;

void installQtTranslations(QApplication& app, const QString& appName, const QString& resourcesPath);
} // namespace QtUtil
