#include "keptsources.hpp"

#include <chrono>
#include <cstdint>

#include <components/contentstore/store.hpp>

namespace MWRender
{
    KeptSources::KeptSources(
        ContentStore::Store& store, const std::uint32_t day, const std::chrono::steady_clock::duration every)
        : mIndex(store.getDirectory() / sIndexName)
        , mWrites(store, sIndexName, std::chrono::steady_clock::now(), every)
        , mDay(day)
    {
    }

    KeptSources::~KeptSources()
    {
        mIndex.dropUnnamed(mDay);
        if (mIndex.isChanged())
            mWrites.hand(mIndex.serialise());
    }

    std::optional<Rtx::SourceRecord> KeptSources::find(const std::string_view path, const std::uint64_t stamp)
    {
        return mIndex.find(path, stamp, mDay);
    }

    void KeptSources::file(const std::string_view path, const std::uint64_t stamp, const Rtx::SourceRecord& record)
    {
        mIndex.file(path, stamp, record, mDay);
        if (mWrites.claim(std::chrono::steady_clock::now()))
            mWrites.hand(mIndex.serialise());
    }
}
