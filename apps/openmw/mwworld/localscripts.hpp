#pragma once

#include <list>
#include <string>
#include <vector>

#include "ptr.hpp"

namespace MWWorld {
class ESMStore;
class CellStore;
class RefData;

/// The local scripts that run: those in the cells it was given, and those the player carries, which stand in no cell.
class LocalScripts {
    std::list<std::pair<ESM::RefId, Ptr>> mScripts;
    std::list<std::pair<ESM::RefId, Ptr>>::iterator mIter;
    std::vector<const CellStore*> mCells;
    const MWWorld::ESMStore& mStore;

public:
    explicit LocalScripts(const MWWorld::ESMStore& store);

    void startIteration();
    ///< Set the iterator to the begin of the script list.

    bool getNext(std::pair<ESM::RefId, Ptr>& script);
    ///< Get next local script whose automatic execution is enabled.
    /// @return Did we get a script?

    void add(const ESM::RefId& scriptName, const Ptr& ptr);
    ///< Runs the script of `ptr`. Nothing in a cell that does not run, whose scripts `addCell` lists.

    void addCell(CellStore* cell);
    ///< Runs the scripts of a cell, until `clearCell`.

    void clear();
    ///< Clear active local scripts collection.

    void clearCell(CellStore* cell);
    ///< Stops the scripts of a cell.

    void remove(const MWWorld::CellRef* ref);

    void remove(const Ptr& ptr);
    ///< Remove script for given reference (ignored if reference does not have a script listed).

    bool isRunning(const ESM::RefId&, const Ptr&) const;
    ///< Is the local script registered for an active object and not paused?
};
} // namespace MWWorld
