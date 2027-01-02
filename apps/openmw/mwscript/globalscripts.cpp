#include "globalscripts.hpp"

#include <cstddef>
#include <cstdint>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/scriptmanager.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <apps/openmw/mwworld/worldmodel.hpp>
#include <components/debug/debuglog.hpp>
#include <components/esm3/esmwriter.hpp>
#include <components/esm3/globalscript.hpp>
#include <components/esm3/loadscpt.hpp>
#include <components/esm3/loadsscr.hpp>

#include "interpretercontext.hpp"

namespace MWScript {
void GlobalScriptDesc::setTarget(const MWWorld::Ptr& target) {
    mTargetNumber = {};
    mTargetId = {};
    if (target.isEmpty()) {
        return;
    }
    mTargetId = target.getCellRef().getRefId();
    if (target != MWBase::Environment::get().getWorld()->getPlayerPtr()) {
        MWBase::Environment::get().getWorldModel()->registerPtr(target);
        mTargetNumber = target.getCellRef().getRefNum();
    }
}

MWWorld::Ptr GlobalScriptDesc::findTarget() {
    if (mTargetNumber.isSet()) {
        return MWBase::Environment::get().getWorldModel()->getPtr(mTargetNumber);
    }
    if (mTargetId.empty()) {
        return MWWorld::Ptr();
    }
    const MWWorld::Ptr named = MWBase::Environment::get().getWorld()->searchPtr(mTargetId, false);
    setTarget(named);
    return named;
}

GlobalScripts::GlobalScripts(const MWWorld::ESMStore& store)
    : mStore(store) {}

void GlobalScripts::addScript(const ESM::RefId& name, const MWWorld::Ptr& target) {
    const auto iter = mScripts.find(name);

    if (iter == mScripts.end()) {
        if (const ESM::Script* script = mStore.get<ESM::Script>().search(name)) {
            auto desc = std::make_shared<GlobalScriptDesc>();
            desc->setTarget(target);
            desc->mRunning = true;
            desc->mLocals.configure(*script);
            mScripts.insert(std::make_pair(name, desc));
        } else {
            Log(Debug::Error) << "Failed to add global script " << name << ": script record not found";
        }
    } else if (!iter->second->mRunning) {
        iter->second->mRunning = true;
        iter->second->setTarget(target);
    }
}

void GlobalScripts::removeScript(const ESM::RefId& name) {
    const auto iter = mScripts.find(name);

    if (iter != mScripts.end()) {
        iter->second->mRunning = false;
    }
}

bool GlobalScripts::isRunning(const ESM::RefId& name) const {
    const auto iter = mScripts.find(name);

    if (iter == mScripts.end()) {
        return false;
    }

    return iter->second->mRunning;
}

void GlobalScripts::run() {
    for (const auto& script : mScripts) {
        if (script.second->mRunning) {
            MWScript::InterpreterContext context(script.second);
            if (!MWBase::Environment::get().getScriptManager()->run(script.first, context)) {
                script.second->mRunning = false;
            }
        }
    }
}

void GlobalScripts::clear() {
    mScripts.clear();
}

void GlobalScripts::addStartup() {
    // make list of global scripts to be added
    std::vector<ESM::RefId> scripts;

    scripts.emplace_back(ESM::RefId::stringRefId("main"));

    for (const auto& entry : mStore.get<ESM::StartScript>()) {
        scripts.push_back(entry.mId);
    }

    // add scripts
    for (auto& script : scripts) {
        try {
            addScript(script);
        } catch (const std::exception& exception) {
            Log(Debug::Error) << "Failed to add start script " << script << " because an exception has "
                              << "been thrown: " << exception.what();
        }
    }
}

std::size_t GlobalScripts::countSavedGameRecords() const {
    return mScripts.size();
}

void GlobalScripts::write(ESM::ESMWriter& writer, Loading::Listener& progress) const {
    for (const auto& [id, desc] : mScripts) {
        ESM::GlobalScript script;
        script.mId = id;
        script.mTargetId = desc->mTargetId;
        script.mTargetRef = desc->mTargetNumber;

        desc->mLocals.write(script.mLocals, id);

        script.mRunning = desc->mRunning;

        writer.startRecord(ESM::REC_GSCR);
        script.save(writer);
        writer.endRecord(ESM::REC_GSCR);
    }
}

bool GlobalScripts::readRecord(ESM::ESMReader& reader, std::uint32_t type) {
    if (type == ESM::REC_GSCR) {
        ESM::GlobalScript script;
        script.load(reader);

        auto iter = mScripts.find(script.mId);

        if (iter == mScripts.end()) {
            if (const ESM::Script* scriptRecord = mStore.get<ESM::Script>().search(script.mId)) {
                try {
                    auto desc = std::make_shared<GlobalScriptDesc>();
                    desc->mTargetNumber = script.mTargetRef;
                    desc->mTargetId = script.mTargetId;
                    desc->mLocals.configure(*scriptRecord);

                    iter = mScripts.insert(std::make_pair(script.mId, desc)).first;
                } catch (const std::exception& exception) {
                    Log(Debug::Error) << "Failed to add start script " << script.mId
                                      << " because an exception has been thrown: " << exception.what();

                    return true;
                }
            } else { // script does not exist anymore
                return true;
            }
        }

        iter->second->mRunning = script.mRunning;
        iter->second->mLocals.read(script.mLocals, script.mId);

        return true;
    }

    return false;
}

Locals& GlobalScripts::getLocals(const ESM::RefId& name) {
    auto iter = mScripts.find(name);

    if (iter == mScripts.end()) {
        const ESM::Script* script = mStore.get<ESM::Script>().find(name);

        auto desc = std::make_shared<GlobalScriptDesc>();
        desc->mLocals.configure(*script);

        iter = mScripts.emplace(name, desc).first;
    }

    return iter->second->mLocals;
}

GlobalScriptDesc* GlobalScripts::getScriptIfPresent(const ESM::RefId& name) const {
    auto iter = mScripts.find(name);
    if (iter == mScripts.end()) {
        return nullptr;
    }
    return iter->second.get();
}
} // namespace MWScript
