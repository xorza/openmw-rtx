#include "application.hpp"

#include <cstdint>
#include <exception>

#include <components/debug/debuglog.hpp>
#include <components/graphite/look.hpp>
#include <components/misc/scalableicon.hpp>

namespace Platform {
namespace {
void qtMessageHandler(QtMsgType type, const QMessageLogContext& context, const QString& msg) {
    const Debug::Level level = [&] {
        switch (type) {
            case QtDebugMsg:
                return Debug::Debug;
            case QtInfoMsg:
                return Debug::Info;
            case QtWarningMsg:
                return Debug::Warning;
            case QtCriticalMsg:
            case QtFatalMsg:
                return Debug::Error;
            default:
                return Debug::Debug;
        }
    }();

    Log(level) << qUtf8Printable(qFormatLogMessage(type, context, msg));
}
} // namespace

Application::Application(std::int32_t& argc, char* argv[])
    : QApplication(argc, argv) {
    qInstallMessageHandler(qtMessageHandler);
    Graphite::apply();
}

bool Application::notify(QObject* receiver, QEvent* event) {
    try {
        if (event->type() == QEvent::ThemeChange || event->type() == QEvent::PaletteChange) {
            Misc::ScalableIcon::updateAllIcons();
        }

        return QApplication::notify(receiver, event);
    } catch (const std::exception& exception) {
        Log(Debug::Error) << "An exception has been caught: " << exception.what();
    }

    return false;
}
} // namespace Platform
