#include "navpremises.hpp"

#include <format>

#include <apps/rtxtool/instruments/jsontext.hpp>

#include "premises.hpp"

namespace RtxTool {
std::string recordHeaderLine(const NavPremises& premises) {
    std::string content;
    for (const std::string& file : premises.mIdentity.mContent) {
        content += (content.empty() ? "" : ", ") + jsonString(file);
    }
    return std::format(
        R"({{"header": {{"record": {}, "shared": ["kind", "asserts", "cpus", "cell", "every", "content"], )"
        R"("build": {}, "kind": {}, "asserts": {}, "cpus": {}, "cell": {}, "every": {}, "content": [{}]}}}})"
        "\n",
        sRecordVersion, jsonString(premises.mIdentity.mBuild), jsonString(premises.mKind), premises.mAsserts,
        premises.mCpus, jsonString(premises.mCell), premises.mEvery, content
    );
}
} // namespace RtxTool
