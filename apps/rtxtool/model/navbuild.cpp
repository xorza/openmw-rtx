#include "navbuild.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <iterator>
#include <map>
#include <memory>
#include <span>
#include <system_error>

#include <apps/rtxtool/instruments/jsontext.hpp>
#include <components/common/bytes/mebibytes.hpp>

#include "blockfile.hpp"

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

std::vector<PlaceMoved> findMoved(const std::span<const PlaceMeshes> now, const std::span<const PlaceMeshes> before) {
    struct Sides {
        std::span<const std::uint64_t> mNow;
        std::span<const std::uint64_t> mBefore;
    };

    std::map<std::string_view, Sides> places;
    for (const PlaceMeshes& place : now) {
        places[place.mPlace].mNow = place.mMeshes;
    }
    for (const PlaceMeshes& place : before) {
        places[place.mPlace].mBefore = place.mMeshes;
    }

    std::vector<PlaceMoved> moved;
    std::vector<std::uint64_t> same;
    for (const auto& [name, sides] : places) {
        same.clear();
        std::ranges::set_intersection(sides.mNow, sides.mBefore, std::back_inserter(same));
        const std::size_t meshes = std::max(sides.mNow.size(), sides.mBefore.size());
        if (same.size() != meshes) {
            moved.push_back({ .mPlace = std::string(name), .mMoved = meshes - same.size(), .mMeshes = meshes });
        }
    }
    return moved;
}

std::string describeMeshes(const std::span<const PlaceMeshes> places) {
    std::string text;
    for (const PlaceMeshes& place : places) {
        text += '[' + place.mPlace + "]\n";
        for (std::size_t i = 0; i < place.mMeshes.size(); ++i) {
            std::format_to(std::back_inserter(text), "{}{:016x}", i == 0 ? "meshes = " : ", ", place.mMeshes[i]);
        }
        text += place.mMeshes.empty() ? "" : "\n";
    }
    return text;
}

std::vector<PlaceMeshes> readMeshes(const BlockFile& file) {
    std::vector<PlaceMeshes> places;
    places.reserve(file.getBlocks().size());
    for (const Block& block : file.getBlocks()) {
        PlaceMeshes& place = places.emplace_back(PlaceMeshes{ .mPlace = block.mName, .mMeshes = {} });
        for (const BlockField& field : block.mFields) {
            if (field.mName != "meshes") {
                file.refuseUnknown(field, "record of meshes");
            }
            for (const std::string& name : splitNames(field.mValue)) {
                std::uint64_t mesh = 0;
                const char* const end = std::to_address(name.end());
                const auto [last, failed] = std::from_chars(std::to_address(name.begin()), end, mesh, 16);
                if (failed != std::errc() || last != end) {
                    file.refuseValue(field, "is not a list of digests");
                }
                place.mMeshes.push_back(mesh);
            }
        }
        std::ranges::sort(place.mMeshes);
    }
    return places;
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
