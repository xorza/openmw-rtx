#include "navbuild.hpp"

#include <format>
#include <span>

#include <apps/rtxtool/instruments/jsontext.hpp>
#include <components/common/bytes/mebibytes.hpp>

namespace RtxTool {
namespace {
constexpr std::array<std::string_view, static_cast<std::size_t>(NavPlaceKind::Count)> sPlaceNames{ "rooms",
    "outdoors" };
constexpr std::array<std::string_view, static_cast<std::size_t>(NavMeshKind::Count)> sMeshNames{ "nothing", "ground",
    "ground and water", "water" };

struct Total {
    std::uint64_t mCount = 0;
    double mSum = 0.0;
};

Total totalOf(const std::span<const NavSpread> spreads) {
    Total total;
    for (const NavSpread& spread : spreads) {
        total.mCount += spread.mCount;
        total.mSum += spread.mSum;
    }
    return total;
}

double shareOf(const double part, const double whole) {
    return whole > 0.0 ? 100.0 * part / whole : 0.0;
}

/// `{"<name>": {…}, …}`.
std::string spreadsToJson(const std::span<const std::string_view> names, const std::span<const NavSpread> spreads) {
    std::string text;
    for (std::size_t i = 0; i < spreads.size(); ++i) {
        text += std::format("{}{}: {}", i == 0 ? "" : ", ", jsonString(names[i]), spreads[i].toJson());
    }
    return '{' + text + '}';
}
} // namespace

std::string_view nameOf(const NavPlaceKind kind) {
    return sPlaceNames[static_cast<std::size_t>(kind)];
}

std::string_view nameOf(const NavMeshKind kind) {
    return sMeshNames[static_cast<std::size_t>(kind)];
}

NavMeshKind kindOfMesh(const bool hasGround, const bool hasWater) {
    if (hasGround) {
        return hasWater ? NavMeshKind::GroundAndWater : NavMeshKind::Ground;
    }
    return hasWater ? NavMeshKind::Water : NavMeshKind::Nothing;
}

std::string describeBuild(const NavBuild& build) {
    const Total places = totalOf(build.mPlaces);
    const Total meshes = totalOf(build.mMeshes);
    std::string text = std::format(
        "{} places in {:.2f} s on {} thread{}{}\n", places.mCount, build.mSeconds, build.mThreads,
        build.mThreads == 1 ? "" : "s",
        build.mCpuSeconds.has_value() ? std::format(", {:.1f} s of the processors'", *build.mCpuSeconds) : std::string()
    );
    for (std::size_t i = 0; i < build.mPlaces.size(); ++i) {
        const NavSpread& kind = build.mPlaces[i];
        text += std::format(
            "  {:<16} {:>7}  {:>5.1f}% of the time, median {:>7.1f} ms, p99 {:>7.1f} ms, longest {:>7.1f} ms\n",
            sPlaceNames[i], kind.mCount, shareOf(kind.mSum, places.mSum), kind.mMedian, kind.mP99, kind.mMost
        );
    }
    text += std::format("{} meshes, {:.1f} MiB stored\n", meshes.mCount, Common::mebibytes(build.mStoredBytes));
    for (std::size_t i = 0; i < build.mMeshes.size(); ++i) {
        const NavSpread& kind = build.mMeshes[i];
        text += std::format(
            "  {:<16} {:>7}  {:>5.1f}% of them, polygons at the median {:.0f}, p99 {:.0f}, most {:.0f}\n",
            sMeshNames[i], kind.mCount, shareOf(static_cast<double>(kind.mCount), static_cast<double>(meshes.mCount)),
            kind.mMedian, kind.mP99, kind.mMost
        );
    }
    return text + "digest " + build.mDigest + '\n';
}

std::string recordBuildLine(const NavBuild& build) {
    return std::format(
        R"({{"build": {{"threads": {}, "seconds": {}, "cpuSeconds": {}, "storedBytes": {}, "digest": {}, )"
        R"("placeMs": {}, "polygons": {}}}}})"
        "\n",
        build.mThreads, jsonNumber(build.mSeconds, 3), jsonOptional(build.mCpuSeconds), build.mStoredBytes,
        jsonString(build.mDigest), spreadsToJson(sPlaceNames, build.mPlaces), spreadsToJson(sMeshNames, build.mMeshes)
    );
}
} // namespace RtxTool
