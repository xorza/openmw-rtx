#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

#include <components/esm/defs.hpp>
#include <components/esm/esmcommon.hpp>
#include <components/misc/constants.hpp>
#include <components/vfs/pathutil.hpp>

#include "landrecorddata.hpp"

namespace ESM
{

    class ESMReader;
    class ESMWriter;

    /*
     * Landscape data.
     */

    struct Land
    {
        constexpr static RecNameInts sRecordId = REC_LAND;

        /// Return a string descriptor for this record type. Currently used for debugging / error logs only.
        static std::string_view getRecordType() { return "Land"; }

        Land() = default;

        Land(const Land& land);

        Land(Land&& other) = default;

        Land& operator=(const Land& land);

        Land& operator=(Land&& land) = default;
        ~Land() = default;

        // Only first four bits seem to be used, don't know what they mean.
        std::uint32_t mFlags = 0;
        // Map coordinates.
        std::int32_t mX = 0;
        std::int32_t mY = 0;

        // Plugin index, used to reference the correct material palette.
        std::int32_t getPlugin() const { return mContext.index; }
        void setPlugin(std::int32_t index) { mContext.index = index; }

        // File context. This allows the ESM reader to be 'reset' to this
        // location later when we are ready to load the full data set.
        // In the editor, there may not be a file associated with the Land,
        // in which case the filename will be empty.
        ESM_Context mContext;

        std::int32_t mDataTypes = 0;

        enum
        {
            DATA_VNML = 1,
            DATA_VHGT = 2,
            DATA_WNAM = 4,
            DATA_VCLR = 8,
            DATA_VTEX = 16
        };

        enum Flags
        {
            Flag_HeightsNormals = 0x1,
            Flag_Colors = 0x2,
            Flag_Textures = 0x4
        };

        // default texture for tiles without an assigned texture
        static constexpr VFS::Path::NormalizedView sDefaultTexture{ "_land_default.dds" };

        // default height to use in case there is no Land record
        static constexpr std::int32_t DEFAULT_HEIGHT = -2048;

        // number of vertices per side
        static constexpr std::int32_t LAND_SIZE = LandRecordData::sLandSize;

        // cell terrain size in world coords
        static constexpr std::int32_t REAL_SIZE = Constants::CellSizeInUnits;

        // total number of vertices
        static constexpr std::int32_t LAND_NUM_VERTS = LandRecordData::sLandNumVerts;

        static constexpr std::int32_t sHeightScale = 8;

        // number of textures per side of land
        static constexpr std::int32_t LAND_TEXTURE_SIZE = LandRecordData::sLandTextureSize;

        // total number of textures per land
        static constexpr std::int32_t LAND_NUM_TEXTURES = LandRecordData::sLandNumTextures;

        static constexpr std::size_t sGlobalMapLodSizeSqrt = 9;

        static constexpr std::size_t sGlobalMapLodSize = sGlobalMapLodSizeSqrt * sGlobalMapLodSizeSqrt;

        using LandData = ESM::LandRecordData;

        // low-LOD heightmap (used for rendering the global map)
        std::array<std::int8_t, sGlobalMapLodSize> mWnam{};

        mutable std::unique_ptr<LandData> mLandData;

        void load(ESMReader& esm, bool& isDeleted);
        void save(ESMWriter& esm, bool isDeleted = false) const;

        void blank();

        void loadData(std::int32_t dataTypes) const;

        void loadData(std::int32_t dataTypes, LandData& data) const;

        /**
         * Frees memory allocated for mLandData
         */
        void unloadData();

        /// Check if given data type is loaded
        bool isDataLoaded(std::int32_t flags) const;

        /// Return land data with at least the data types specified in \a flags loaded (if they
        /// are available). Will return a 0-pointer if there is no data for any of the
        /// specified types.
        const LandData* getLandData(std::int32_t flags) const;

        /// Return land data without loading first anything. Can return a 0-pointer.
        const LandData* getLandData() const { return mLandData.get(); }

        /// Return land data without loading first anything. Can return a 0-pointer.
        LandData* getLandData() { return mLandData.get(); }

        /// \attention Must not be called on objects that aren't fully loaded.
        ///
        /// \note Added data fields will be uninitialised
        void add(std::int32_t flags);
    };

    void loadLandRecordData(std::int32_t dataTypes, ESMReader& reader, LandRecordData& data);

    void generateWnam(const std::array<float, LandRecordData::sLandNumVerts>& heights,
        std::array<std::int8_t, Land::sGlobalMapLodSize>& wnam);
}
