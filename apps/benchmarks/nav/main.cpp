#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <utility>

#include <benchmark/benchmark.h> // IWYU pragma: keep: the library's one public header

#include <components/platform/process.hpp>

#include "benches.hpp"
#include "workload.hpp"

int main(std::int32_t argc, char** argv) {
    benchmark::Initialize(&argc, argv);
    if (benchmark::ReportUnrecognizedArguments(argc, argv)) {
        return EXIT_FAILURE;
    }
    Platform::Process::keepToPerformanceCores();
    try {
        for (Nav::Benches::Workload& workload : Nav::Benches::readWorkloads()) {
            Nav::Benches::registerTileBuild(std::make_shared<const Nav::Benches::Workload>(std::move(workload)));
        }
    } catch (const std::exception& failure) {
        std::cerr << failure.what() << '\n';
        return EXIT_FAILURE;
    }
    Nav::Benches::registerScene();
    Nav::Benches::registerStore();
    Nav::Benches::registerQueries();
    benchmark::RunSpecifiedBenchmarks();
    benchmark::Shutdown();
    return EXIT_SUCCESS;
}
