#pragma once

#include <cstdint>
#include <map>
#include <utility>
#include <vector>

#include <osg/ref_ptr>

namespace ESM {
struct Pathgrid;
}

namespace osg {
class Group;
class Geometry;
} // namespace osg

namespace MWWorld {
class Ptr;
class CellStore;
} // namespace MWWorld

namespace MWRender {
class Pathgrid {
    bool mPathgridEnabled = false;

    void togglePathgrid();

    using CellList = std::vector<const MWWorld::CellStore*>;
    CellList mActiveCells;

    osg::ref_ptr<osg::Group> mRootNode;

    osg::ref_ptr<osg::Group> mPathGridRoot;

    using ExteriorPathgridNodes = std::map<std::pair<std::int32_t, std::int32_t>, osg::ref_ptr<osg::Group>>;
    ExteriorPathgridNodes mExteriorPathgridNodes;
    osg::ref_ptr<osg::Group> mInteriorPathgridNode;

    void enableCellPathgrid(const MWWorld::CellStore* store);
    void disableCellPathgrid(const MWWorld::CellStore* store);

public:
    explicit Pathgrid(osg::ref_ptr<osg::Group> root);
    ~Pathgrid();
    Pathgrid(const Pathgrid&) = delete;
    Pathgrid& operator=(const Pathgrid&) = delete;
    bool toggleRenderMode(std::int32_t mode);

    void addCell(const MWWorld::CellStore* store);
    void removeCell(const MWWorld::CellStore* store);
};

} // namespace MWRender
