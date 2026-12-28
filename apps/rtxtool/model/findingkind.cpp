#include "findingkind.hpp"

#include <array>
#include <cassert>
#include <cstddef>
#include <format>
#include <optional>
#include <string>
#include <string_view>

namespace RtxTool
{
    namespace
    {
        struct KindRow
        {
            FindingKind mKind;
            std::string_view mName;
            FindingVerdict mVerdict;
            FindingPlaced mPlaced;
        };

        constexpr std::array<KindRow, static_cast<std::size_t>(FindingKind::Count)> sKinds{ {
            { FindingKind::NotFinite, "not-finite", FindingVerdict::Fault, FindingPlaced::First },
            { FindingKind::Refused, "refused", FindingVerdict::Fault, FindingPlaced::First },
            { FindingKind::CheckFailed, "check", FindingVerdict::Fault, FindingPlaced::First },
            { FindingKind::LogError, "log-error", FindingVerdict::Fault, FindingPlaced::First },
            { FindingKind::Outrun, "outrun", FindingVerdict::Fault, FindingPlaced::First },
            { FindingKind::LegFailed, "leg-failed", FindingVerdict::Fault, FindingPlaced::First },
            { FindingKind::Hitch, "hitch", FindingVerdict::Cost, FindingPlaced::Worst },
            { FindingKind::SlowFrames, "slow-frames", FindingVerdict::Cost, FindingPlaced::Worst },
            { FindingKind::LogWarning, "log-warning", FindingVerdict::Cost, FindingPlaced::First },
            { FindingKind::Growth, "growth", FindingVerdict::Cost, FindingPlaced::First },
            { FindingKind::Starved, "starved", FindingVerdict::Cost, FindingPlaced::First },
            { FindingKind::StandInDrawn, "stand-in", FindingVerdict::Cost, FindingPlaced::First },
            { FindingKind::BelowWant, "below-want", FindingVerdict::Cost, FindingPlaced::First },
            { FindingKind::Pop, "pop", FindingVerdict::Fault, FindingPlaced::First },
            { FindingKind::LateStand, "late-stand", FindingVerdict::Cost, FindingPlaced::First },
            { FindingKind::LevelStep, "level-step", FindingVerdict::Cost, FindingPlaced::First },
            { FindingKind::HeldAtCrossing, "held-at-crossing", FindingVerdict::Cost, FindingPlaced::Worst },
            { FindingKind::Mark, "mark", FindingVerdict::Mark, FindingPlaced::First },
        } };

        static_assert(
            [] {
                for (std::size_t at = 0; at < sKinds.size(); ++at)
                    if (static_cast<std::size_t>(sKinds[at].mKind) != at)
                        return false;
                return true;
            }(),
            "a finding kind out of the enum's order");

        const KindRow& rowOf(const FindingKind kind)
        {
            assert(kind != FindingKind::Count);
            return sKinds[static_cast<std::size_t>(kind)];
        }
    }

    std::string_view findingName(const FindingKind kind)
    {
        return rowOf(kind).mName;
    }

    std::optional<FindingKind> findingNamed(const std::string_view name)
    {
        for (const KindRow& row : sKinds)
            if (row.mName == name)
                return row.mKind;
        return std::nullopt;
    }

    FindingVerdict verdictOf(const FindingKind kind)
    {
        return rowOf(kind).mVerdict;
    }

    std::string listFindingKinds(const FindingVerdict verdict)
    {
        std::string list;
        for (const KindRow& row : sKinds)
            if (row.mVerdict == verdict)
                list += std::format("{}{}", list.empty() ? "" : ", ", row.mName);
        return list;
    }

    FindingPlaced placedOf(const FindingKind kind)
    {
        return rowOf(kind).mPlaced;
    }
}
