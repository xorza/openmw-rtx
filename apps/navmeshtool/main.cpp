#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <map>
#include <regex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include <boost/program_options/options_description.hpp>
#include <boost/program_options/parsers.hpp>
#include <boost/program_options/value_semantic.hpp>
#include <boost/program_options/variables_map.hpp>

#include <components/debug/debugging.hpp>
#include <components/debug/debuglog.hpp>
#include <components/detournavigator/agentbounds.hpp>
#include <components/detournavigator/navmeshtilestore.hpp>
#include <components/detournavigator/recastglobalallocator.hpp>
#include <components/detournavigator/settings.hpp>
#include <components/esm3/readerscache.hpp>
#include <components/esm3/variant.hpp>
#include <components/esmloader/esmdata.hpp>
#include <components/esmloader/load.hpp>
#include <components/fallback/fallback.hpp>
#include <components/fallback/validate.hpp>
#include <components/files/collections.hpp>
#include <components/files/configurationmanager.hpp>
#include <components/files/conversion.hpp>
#include <components/files/multidircollection.hpp>
#include <components/misc/convert.hpp>
#include <components/platform/file.hpp>
#include <components/platform/platform.hpp>
#include <components/resource/bgsmfilemanager.hpp>
#include <components/resource/bulletshapemanager.hpp>
#include <components/resource/imagemanager.hpp>
#include <components/resource/niffilemanager.hpp>
#include <components/resource/scenemanager.hpp>
#include <components/resource/sptfilemanager.hpp>
#include <components/sceneutil/workqueue.hpp>
#include <components/settings/settings.hpp>
#include <components/settings/values.hpp>
#include <components/toutf8/toutf8.hpp>
#include <components/version/version.hpp>
#include <components/vfs/manager.hpp>
#include <components/vfs/registerarchives.hpp>

#include "navmesh.hpp"
#include "worldspacedata.hpp"

namespace NavMeshTool
{
    namespace
    {
        namespace bpo = boost::program_options;

        using StringsVector = std::vector<std::string>;

        constexpr std::string_view applicationName = "NavMeshTool";

        bpo::options_description makeOptionsDescription()
        {
            bpo::options_description result;
            auto addOption = result.add_options();
            addOption("help", "print help message");

            addOption("version", "print version information and quit");

            addOption("data",
                bpo::value<Files::MaybeQuotedPathContainer>()
                    ->default_value(Files::MaybeQuotedPathContainer(), "data")
                    ->multitoken()
                    ->composing(),
                "set data directories (later directories have higher priority)");

            addOption("data-local",
                bpo::value<Files::MaybeQuotedPathContainer::value_type>()->default_value(
                    Files::MaybeQuotedPathContainer::value_type(), ""),
                "set local data directory (highest priority)");

            addOption("fallback-archive",
                bpo::value<StringsVector>()
                    ->default_value(StringsVector(), "fallback-archive")
                    ->multitoken()
                    ->composing(),
                "set fallback BSA archives (later archives have higher priority)");

            addOption("content",
                bpo::value<StringsVector>()->default_value(StringsVector(), "")->multitoken()->composing(),
                "content file(s): esm/esp, or omwgame/omwaddon/omwscripts");

            addOption("encoding", bpo::value<std::string>()->default_value("win1252"),
                "Character encoding used in OpenMW game messages:\n"
                "\n\twin1250 - Central and Eastern European such as Polish, Czech, Slovak, Hungarian, Slovene, "
                "Bosnian, Croatian, Serbian (Latin script), Romanian and Albanian languages\n"
                "\n\twin1251 - Cyrillic alphabet such as Russian, Bulgarian, Serbian Cyrillic and other languages\n"
                "\n\twin1252 - Western European (Latin) alphabet, used by default");

            addOption("fallback",
                bpo::value<Fallback::FallbackMap>()
                    ->default_value(Fallback::FallbackMap(), "")
                    ->multitoken()
                    ->composing(),
                "fallback values");

            addOption("threads",
                bpo::value<std::size_t>()->default_value(
                    std::max<std::size_t>(std::thread::hardware_concurrency() - 1, 1)),
                "number of threads for parallel processing");

            addOption("process-interior-cells", bpo::value<bool>()->implicit_value(true)->default_value(false),
                "build navmesh for interior cells");

            addOption("write-binary-log", bpo::value<bool>()->implicit_value(true)->default_value(false),
                "write progress in binary messages to be consumed by the launcher");

            addOption("collect-stats", bpo::value<bool>()->implicit_value(true)->default_value(false),
                "collect statistics for generated navmesh tiles including existing ones stored in database");

            addOption("worldspace-filter", bpo::value<std::string>()->default_value(".*"),
                "Regular expression to filter in specified worldspaces in modified ECMAScript grammar (see "
                "https://en.cppreference.com/w/cpp/regex/ecmascript.html)");

            Files::ConfigurationManager::addCommonOptions(result);

            return result;
        }

        std::int32_t runNavMeshTool(std::int32_t argc, char* argv[])
        {
            Platform::init();

            bpo::options_description desc = makeOptionsDescription();

            bpo::parsed_options options = bpo::command_line_parser(argc, argv).options(desc).allow_unregistered().run();
            bpo::variables_map variables;

            bpo::store(options, variables);
            bpo::notify(variables);

            if (variables.contains("help"))
            {
                Debug::getRawStdout() << desc << std::endl;
                return 0;
            }

            Files::ConfigurationManager config;
            config.processPaths(variables, std::filesystem::current_path());
            config.readConfiguration(variables, desc);

            Debug::setupLogging(config.getLogPath(), config.getUserDataPath(), applicationName);

            const std::string encoding(variables["encoding"].as<std::string>());
            Log(Debug::Info) << ToUTF8::encodingUsingMessage(encoding);
            ToUTF8::Utf8Encoder encoder(ToUTF8::calculateEncoding(encoding));

            Files::PathContainer dataDirs(asPathContainer(variables["data"].as<Files::MaybeQuotedPathContainer>()));

            auto local = variables["data-local"].as<Files::MaybeQuotedPathContainer::value_type>();
            if (!local.empty())
                dataDirs.push_back(std::move(local));

            config.filterOutNonExistingPaths(dataDirs);

            const auto& resDir = variables["resources"].as<Files::MaybeQuotedPath>();
            Log(Debug::Info) << Version::getOpenmwVersionDescription();
            dataDirs.insert(dataDirs.begin(), resDir / "vfs");
            const Files::Collections fileCollections(dataDirs);
            const auto& archives = variables["fallback-archive"].as<StringsVector>();
            StringsVector contentFiles{ "builtin.omwscripts" };
            const auto& configContentFiles = variables["content"].as<StringsVector>();
            contentFiles.insert(contentFiles.end(), configContentFiles.begin(), configContentFiles.end());
            const std::size_t threadsNumber = variables["threads"].as<std::size_t>();

            if (threadsNumber < 1)
            {
                std::cerr << "Invalid threads number: " << threadsNumber << ", expected >= 1";
                return -1;
            }

            const bool processInteriorCells = variables["process-interior-cells"].as<bool>();
            const bool writeBinaryLog = variables["write-binary-log"].as<bool>();
            const bool collectStats = variables["collect-stats"].as<bool>();

            const std::regex worldspaceFilter(variables["worldspace-filter"].as<std::string>());

            if (writeBinaryLog)
                Platform::File::makeStandardErrorBinary();

            Fallback::Map::init(variables["fallback"].as<Fallback::FallbackMap>().mMap);

            VFS::Manager vfs;

            Settings::Manager::load(config);

            VFS::registerArchives(&vfs, fileCollections, archives, true, Settings::general().mIgnoredDataNames,
                &encoder.getStatelessEncoder());

            const DetourNavigator::AgentBounds agentBounds{
                Settings::game().mActorCollisionShapeType,
                Misc::Convert::toOsg(Settings::game().mDefaultActorPathfindHalfExtents.get()),
            };
            const std::filesystem::path storePath = config.getCachePath() / DetourNavigator::sNavMeshTileStoreFolder;

            Log(Debug::Info) << "Using " << Files::pathToUnicodeString(storePath) << " to store navigation mesh tiles";

            DetourNavigator::NavMeshTileStore store(storePath);

            ESM::ReadersCache readers;
            EsmLoader::Query query;
            query.mLoadActivators = true;
            query.mLoadCells = true;
            query.mLoadContainers = true;
            query.mLoadDoors = true;
            query.mLoadGameSettings = true;
            query.mLoadLands = true;
            query.mLoadStatics = true;
            const EsmLoader::EsmData esmData
                = EsmLoader::loadEsmData(query, contentFiles, fileCollections, readers, &encoder);

            constexpr double expiryDelay = 0;

            // Keeps everything, as the delay did, which nothing here ever applied: a budget of nought found
            // everything in use at its first insertion and never looked again, and what it had evicted was
            // destroyed by a look nothing here makes.
            Resource::CacheBudget cacheBudget(Resource::CacheBudget::sUnbounded);
            Resource::ImageManager imageManager(&vfs, cacheBudget);
            Resource::NifFileManager nifFileManager(&vfs, cacheBudget, &encoder.getStatelessEncoder());
            Resource::BgsmFileManager bgsmFileManager(&vfs, expiryDelay);
            Resource::SptFileManager sptFileManager(&vfs, expiryDelay);
            Resource::SceneManager sceneManager(
                &vfs, &imageManager, &nifFileManager, &bgsmFileManager, &sptFileManager, cacheBudget);
            Resource::BulletShapeManager bulletShapeManager(&vfs, &sceneManager, &nifFileManager, cacheBudget);
            DetourNavigator::RecastGlobalAllocator::init();
            DetourNavigator::Settings navigatorSettings
                = DetourNavigator::makeSettingsFromSettingsManager(Debug::getRecastMaxLogLevel());
            navigatorSettings.mRecast.mSwimHeightScale
                = EsmLoader::getGameSetting(esmData.mGameSettings, "fSwimHeightScale").getFloat();

            const std::unordered_map<ESM::RefId, std::vector<std::size_t>> worldspaceCells
                = collectWorldspaceCells(esmData, processInteriorCells, worldspaceFilter);

            Status status = Status::Ok;
            std::size_t provided = 0;
            std::size_t found = 0;
            std::size_t written = 0;
            std::size_t unwritten = 0;
            std::size_t count = 0;
            GenerateTilesStats stats;

            {
                SceneUtil::WorkQueue workQueue(threadsNumber);

                Log(Debug::Info) << "Using " << threadsNumber << " parallel workers...";

                const GenerateAllNavMeshTilesOptions generateAllNavMeshTilesOptions{
                    .mWriteBinaryLog = writeBinaryLog,
                    .mCollectStats = collectStats,
                };

                NavMeshTilesGenerator generator(
                    agentBounds, navigatorSettings, generateAllNavMeshTilesOptions, store, workQueue);

                for (const auto& [worldspace, cells] : worldspaceCells)
                {
                    WorldspaceData worldspaceData = gatherWorldspaceData(navigatorSettings, readers, vfs,
                        bulletShapeManager, esmData, writeBinaryLog, worldspace, cells);

                    const Status worldspaceStatus = generator.addWorldspace(std::move(worldspaceData));

                    ++count;

                    Log(Debug::Info) << "Processed worldspace (" << count << "/" << worldspaceCells.size() << ") "
                                     << worldspace;

                    if (worldspaceStatus != Status::Ok)
                        break;
                }

                const GenerateTilesResult result = generator.finish();

                status = result.mStatus;
                provided = result.mProvided;
                found = result.mFound;
                written = result.mWritten;
                unwritten = result.mUnwritten;
                stats = result.mStats;
            }

            Log(Debug::Info) << "Generated navmesh for " << provided << " tiles: " << found << " stored already, "
                             << written << " written";
            if (unwritten > 0)
                Log(Debug::Warning) << unwritten << " navmesh tiles could not be written to "
                                    << Files::pathToUnicodeString(storePath) << ", whose first failure is logged above";

            if (collectStats)
            {
                Log(Debug::Info) << "Stats:";
                Log(Debug::Info) << "max polygons per tile = " << stats.mMaxPolyCountPerTile;
            }

            switch (status)
            {
                case Status::Ok:
                    Log(Debug::Info) << "Done";
                    break;
                case Status::Cancelled:
                    Log(Debug::Warning) << "Cancelled";
                    break;
            }

            return 0;
        }
    }
}

int main(std::int32_t argc, char* argv[])
{
    return Debug::wrapApplication(NavMeshTool::runNavMeshTool, argc, argv, NavMeshTool::applicationName);
}
