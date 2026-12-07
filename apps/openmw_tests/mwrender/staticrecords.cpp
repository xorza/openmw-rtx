#include <cstdint>
#include <string>

#include <gtest/gtest.h>

#include <apps/openmw/mwrender/objectstorage.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <components/esm/formid.hpp>
#include <components/esm/gameformat.hpp>
#include <components/esm/refid.hpp>
#include <components/esm4/common.hpp>
#include <components/esm4/loadstat.hpp>

namespace MWRender
{
    namespace
    {
        /// **The model the ray tracer's cells stand is the paging's near answer**: a TES5 static flagged a marker
        /// that has a distant LOD stands only in the distance, as `createChunk` skips it in the active grid, and a
        /// marker without one nowhere. Each flag matters alone, and a marker flag counts only in the formats that
        /// define it.
        TEST(MWRenderStaticRecordsTest, aMarkerStandingOnlyInTheDistanceHasNoNearModel)
        {
            MWWorld::ESMStore store;
            const auto add = [&](std::uint32_t index, ESM::GameFormat format, std::uint32_t flags) {
                ESM4::Static record{};
                record.mId = ESM::FormId{ .mIndex = index, .mContentFile = 0 };
                record.mGameFormat = format;
                record.mFlags = flags;
                record.mModel = std::string("rocks/rock01.nif");
                store.getWritable<ESM4::Static>().insertStatic(record);
                return ESM::RefId(record.mId);
            };
            const ESM::RefId lodMarker = add(0x1, ESM::GameFormat::TES5, ESM4::Rec_Marker | ESM4::Rec_HasDistantLOD);
            const ESM::RefId marker = add(0x2, ESM::GameFormat::TES5, ESM4::Rec_Marker);
            const ESM::RefId distant = add(0x3, ESM::GameFormat::TES5, ESM4::Rec_HasDistantLOD);
            const ESM::RefId plain = add(0x4, ESM::GameFormat::TES5, 0);
            const ESM::RefId oblivion = add(0x5, ESM::GameFormat::TES4, ESM4::Rec_Marker | ESM4::Rec_HasDistantLOD);
            // `findStatic` reads the index `setUp` keeps of the content's records, not the one a dynamic record moves
            store.setUp();

            const StaticRecords records(store);
            const auto modelOf
                = [&](const ESM::RefId& id) { return std::string(records.getModel(records.findType(id), id).value()); };

            EXPECT_EQ(modelOf(lodMarker), "");
            EXPECT_EQ(modelOf(marker), "");
            EXPECT_EQ(modelOf(distant), "rocks/rock01.nif");
            EXPECT_EQ(modelOf(plain), "rocks/rock01.nif");
            EXPECT_EQ(modelOf(oblivion), "rocks/rock01.nif");
        }
    }
}
