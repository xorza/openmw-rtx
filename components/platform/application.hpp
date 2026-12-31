#pragma once

#include <cstdint>

#include <QApplication>
#include <QEvent>

namespace Platform {
/// A Qt program in the fork's own look (`Graphite::apply`), the same on every system, whose Qt messages go to the log.
class Application : public QApplication {
public:
    Application(std::int32_t& argc, char* argv[]);

private:
    bool notify(QObject* receiver, QEvent* event) override;
};
} // namespace Platform
