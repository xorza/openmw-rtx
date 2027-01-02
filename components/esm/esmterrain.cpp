#include "esmterrain.hpp"

#include <cstddef>
#include <cstdint>

#include <components/esm3/loadland.hpp>
#include <components/esm4/loadland.hpp>
#include <components/measures/constants.hpp>

namespace {
constexpr std::uint16_t textures[ESM::LandRecordData::sLandNumTextures]{ 0 };

std::unique_ptr<const ESM::LandRecordData> loadData(
    const ESM::Land& land,
    std::int32_t loadFlags,
    const Files::SharedFile& file
) {
    std::unique_ptr<ESM::LandRecordData> result = std::make_unique<ESM::LandRecordData>();
    land.loadData(loadFlags, *result, file);
    return result;
}
} // namespace

namespace ESM {
LandData::LandData() = default;
}

ESM::LandData::LandData(const ESM::Land& land, std::int32_t loadFlags, const Files::SharedFile& file)
    : mData(loadData(land, loadFlags, file))
    , mHeights(mData->mHeights)
    , mNormals(mData->mNormals)
    , mColors(mData->mColours)
    , mTextures(mData->mTextures)
    , mLoadFlags(mData->mDataLoaded)
    , mMinHeight(mData->mMinHeight)
    , mMaxHeight(mData->mMaxHeight)
    , mSize(Constants::CellSizeInUnits)
    , mLandSize(ESM::Land::LAND_SIZE)
    , mPlugin(land.getPlugin()) {}

ESM::LandData::LandData(const ESM4::Land& land, std::int32_t /*loadFlags*/)
    : mHeightsData(ESM4::Land::sLandNumVerts)
    , mNormals(land.mVertNorm)
    , mColors(land.mVertColr)
    , mTextures(textures)
    , mLoadFlags(land.mDataTypes) // ESM4::Land is always fully loaded. TODO: implement lazy loading
    , mMinHeight(std::numeric_limits<float>::max())
    , mMaxHeight(std::numeric_limits<float>::lowest())
    , mSize(Constants::ESM4CellSizeInUnits)
    , mLandSize(ESM4::Land::sVertsPerSide)
    , mPlugin(land.mId.mContentFile)
    , mIsEsm4(true) {
    float rowOffset = land.mHeightMap.heightOffset;
    for (std::int32_t y = 0; y < mLandSize; y++) {
        rowOffset += static_cast<float>(land.mHeightMap.gradientData[static_cast<std::ptrdiff_t>(y * mLandSize)]);

        const float heightY = rowOffset * ESM4::Land::sHeightScale;
        mHeightsData[static_cast<std::size_t>(y) * static_cast<std::size_t>(mLandSize)] = heightY;
        mMinHeight = std::min(mMinHeight, heightY);
        mMaxHeight = std::max(mMaxHeight, heightY);

        float colOffset = rowOffset;
        for (std::int32_t x = 1; x < mLandSize; x++) {
            colOffset += static_cast<float>(land.mHeightMap.gradientData[y * mLandSize + x]);
            const float heightX = colOffset * ESM4::Land::sHeightScale;
            mMinHeight = std::min(mMinHeight, heightX);
            mMaxHeight = std::max(mMaxHeight, heightX);
            mHeightsData
                [static_cast<std::size_t>(x) + static_cast<std::size_t>(y) * static_cast<std::size_t>(mLandSize)]
                = heightX;
        }
    }

    mHeights = mHeightsData;

    for (std::int32_t i = 0; i < 4; ++i) {
        mEsm4Textures[static_cast<std::size_t>(i)] = land.mTextures[i];
    }
}

namespace ESM {
LandData::~LandData() = default;

std::uint64_t LandData::getHeldBytes() const {
    std::uint64_t bytes = (mData == nullptr ? 0 : sizeof(LandRecordData)) + mHeightsData.capacity() * sizeof(float);
    for (const ESM4::Land::Texture& texture : mEsm4Textures) {
        bytes += texture.layers.capacity() * sizeof(ESM4::Land::TxtLayer);
        for (const ESM4::Land::TxtLayer& layer : texture.layers) {
            bytes += layer.data.capacity() * sizeof(ESM4::Land::VTXT);
        }
    }
    return bytes;
}
} // namespace ESM
