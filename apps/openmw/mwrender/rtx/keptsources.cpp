#include "keptsources.hpp"

#include <chrono>

#include <components/contentstore/store.hpp>

namespace MWRender
{
    namespace
    {
        std::uint32_t today()
        {
            return static_cast<std::uint32_t>(
                std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now()).time_since_epoch().count());
        }
    }

    KeptSources::KeptSources(ContentStore::Store& store, const std::chrono::steady_clock::duration every)
        : mIndex(store.getDirectory() / sIndexName)
        , mWrites(store, sIndexName, std::chrono::steady_clock::now(), every)
        , mDay(today())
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
