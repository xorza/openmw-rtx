#include <cstdint>

#include <QDir>
#include <boost/program_options/options_description.hpp>
#include <boost/program_options/variables_map.hpp>

#include <components/disk/filesystem.hpp>
#include <components/qtutil/application.hpp>
#include <components/qtutil/filepath.hpp>
#include <components/qtutil/translations.hpp>
#include <components/startup/logging.hpp>

#include "mainwizard.hpp"

namespace {
std::int32_t runWizard(std::int32_t argc, char* argv[]) {
    Disk::FileSystem disk;
    boost::program_options::variables_map variables;
    boost::program_options::options_description description;
    Files::ConfigurationManager configurationManager(disk);
    configurationManager.addCommonOptions(description);
    configurationManager.readConfiguration(variables, description, true);

    Startup::setupLogging(configurationManager.getLogPath(), configurationManager.getUserDataPath(), "Wizard");

    QtUtil::Application app(argc, argv);

    // Now we make sure the current dir is set to application path
    QDir dir(QCoreApplication::applicationDirPath());

    QString resourcesPath(".");
    if (!variables["resources"].empty()) {
        resourcesPath = QtUtil::pathToQString(variables["resources"].as<Files::MaybeQuotedPath>().u8string());
    }

    QtUtil::installQtTranslations(app, "wizard", resourcesPath);

    Wizard::MainWizard wizard(std::move(configurationManager));

    wizard.show();
    return app.exec();
}
} // namespace

int main(std::int32_t argc, char* argv[]) {
    return Startup::wrapApplication(runWizard, argc, argv, "Wizard");
}
