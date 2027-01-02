#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include <apps/openmw/mwworld/ptr.hpp>
#include <components/common/containers/algorithm.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/refnum.hpp>

#include "locals.hpp"

namespace ESM {
class ESMWriter;
class ESMReader;
struct FormId;
using RefNum = FormId;
} // namespace ESM

namespace Loading {
class Listener;
}

namespace MWWorld {
class ESMStore;
}

namespace MWScript {
struct GlobalScriptDesc {
    bool mRunning = false;
    Locals mLocals;

    /// What the script was started on: by its number, and by its name alone for the player and for what an old save
    /// names so. Dialogue starts scripts that often never ask for it, so it is found when one does.
    ESM::RefNum mTargetNumber;
    ESM::RefId mTargetId;

    void setTarget(const MWWorld::Ptr& target);

    /// Empty where there is none any more.
    MWWorld::Ptr findTarget();
};

class GlobalScripts {
    const MWWorld::ESMStore& mStore;
    std::map<ESM::RefId, std::shared_ptr<GlobalScriptDesc>> mScripts;

public:
    explicit GlobalScripts(const MWWorld::ESMStore& store);

    void addScript(const ESM::RefId& name, const MWWorld::Ptr& target = MWWorld::Ptr());

    void removeScript(const ESM::RefId& name);

    const std::map<ESM::RefId, std::shared_ptr<GlobalScriptDesc>>& getScripts() const { return mScripts; }

    bool isRunning(const ESM::RefId& name) const;

    void run();
    ///< run all active global scripts

    void clear();

    void addStartup();
    ///< Add startup script

    std::size_t countSavedGameRecords() const;

    void write(ESM::ESMWriter& writer, Loading::Listener& progress) const;

    bool readRecord(ESM::ESMReader& reader, std::uint32_t type);
    ///< Records for variables that do not exist are dropped silently.
    ///
    /// \return Known type?

    Locals& getLocals(const ESM::RefId& name);
    ///< If the script \a name has not been added as a global script yet, it is added
    /// automatically, but is not set to running state.

    GlobalScriptDesc* getScriptIfPresent(const ESM::RefId& name) const;
};
} // namespace MWScript
