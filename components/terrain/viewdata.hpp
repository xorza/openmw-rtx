#pragma once

#include <cstdint>
#include <deque>
#include <memory>
#include <vector>

#include <osg/Node>

#include "view.hpp"

namespace Terrain
{

class QuadTreeNode;

struct ViewDataEntry
{
    ViewDataEntry();

    bool set(QuadTreeNode* node);

    QuadTreeNode* mNode = nullptr;

    std::uint32_t mLodFlags = 0;
    osg::ref_ptr<osg::Node> mRenderingNode;
};

class ViewData : public View
{
public:
    ViewData();
    ~ViewData() override;
    ViewData(const ViewData&) = delete;
    ViewData& operator=(const ViewData&) = delete;

    void add(QuadTreeNode* node);

    void reset() override;

    bool suitableToUse(const osg::Vec4i& activeGrid) const;

    void clear();

    bool contains(const QuadTreeNode* node) const;

    void copyFrom(const ViewData& other);

    std::uint32_t getNumEntries() const { return mNumEntries; }

    ViewDataEntry& getEntry(std::uint32_t i) { return mEntries[i]; }

    double getLastUsageTimeStamp() const { return mLastUsageTimeStamp; }

    void setLastUsageTimeStamp(double timeStamp) { mLastUsageTimeStamp = timeStamp; }

    /// Indicates at least one mNode of mEntries has changed.
    /// @note Such changes may necessitate a revalidation of cached mRenderingNodes elsewhere depending
    /// on the parameters that affect the creation of mRenderingNode.
    bool hasChanged() const { return mChanged; }

    void resetChanged() { mChanged = false; }

    bool hasViewPoint() const { return mHasViewPoint; }

    void setViewPoint(const osg::Vec3f& viewPoint);

    const osg::Vec3f& getViewPoint() const { return mViewPoint; }

    void setActiveGrid(const osg::Vec4i& grid) {
        if (grid != mActiveGrid) {
            mActiveGrid = grid;
            mEntries.clear();
            mNumEntries = 0;
            mNodes.clear();
        }
    }

    std::uint32_t getWorldUpdateRevision() const { return mWorldUpdateRevision; }

    void setWorldUpdateRevision(std::int32_t updateRevision) {
        mWorldUpdateRevision = static_cast<std::uint32_t>(updateRevision);
    }

    void buildNodeIndex();

    void removeNodeFromIndex(const QuadTreeNode* node);

private:
    std::vector<ViewDataEntry> mEntries;
    std::vector<const QuadTreeNode*> mNodes;
    std::uint32_t mNumEntries = 0;
    double mLastUsageTimeStamp = 0.0;
    bool mChanged = false;
    osg::Vec3f mViewPoint;
    bool mHasViewPoint = false;
    osg::Vec4i mActiveGrid;
    std::uint32_t mWorldUpdateRevision = 0;
};

class ViewDataMap
{
public:
    ViewDataMap() = default;

    ViewData* getViewData(
        osg::Object* viewer,
        const osg::Vec3f& viewPoint,
        const osg::Vec4i& activeGrid,
        bool& needsUpdate
    );

    ViewData* createOrReuseView();
    std::unique_ptr<ViewData> createIndependentView() const;

    void clearUnusedViews(double referenceTime);
    void rebuildViews();

    float getReuseDistance() const { return mReuseDistance; }

private:
    std::list<ViewData> mViewVector;

    using ViewerMap = std::map<osg::ref_ptr<osg::Object>, ViewData*>;
    ViewerMap mViewers;

    float mReuseDistance = 150;
    float mExpiryDelay = 1.f; // time in seconds for unused view to be removed

    std::uint32_t mWorldUpdateRevision = 0;

    std::deque<ViewData*> mUsedViews;
    std::deque<ViewData*> mUnusedViews;
};

} // namespace Terrain
