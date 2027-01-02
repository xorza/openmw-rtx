#include "crashvitals.hpp"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <components/files/conversion.hpp>
#include <components/platform/userhome.hpp>
#include <components/vitals/block.hpp>
#include <components/vitals/describe.hpp>

#include "crashpage.hpp"
#include "crashsummary.hpp"

namespace Crash {
namespace {
/// The board's block as it stands, or null where the page holds none.
std::unique_ptr<Vitals::Block> copyBoard(const SharedPage& page) {
    const Vitals::Block* const shared = page.getBoard();
    if (shared == nullptr) {
        return nullptr;
    }
    auto block = std::make_unique<Vitals::Block>();
    Vitals::copyBlock(*shared, *block);
    return block;
}
} // namespace

std::vector<std::string> describeVitals(const SharedPage& page) {
    std::vector<std::string> lines;
    if (const std::unique_ptr<Vitals::Block> block = copyBoard(page)) {
        Vitals::describe(*block, lines);
    }
    if (const std::optional<std::filesystem::path> home = Platform::userHome()) {
        for (std::string& line : lines) {
            nameHome(line, Files::pathToUnicodeString(*home));
        }
    }
    return lines;
}

std::string describeVitalsHistory(const SharedPage& page) {
    std::string table;
    if (const std::unique_ptr<Vitals::Block> block = copyBoard(page); block != nullptr && block->mSeconds.mKept > 0) {
        Vitals::describeHistory(*block, table);
    }
    return table;
}
} // namespace Crash
