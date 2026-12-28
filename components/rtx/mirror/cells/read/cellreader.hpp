#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string_view>
#include <utility>
#include <vector>

#include <boost/container/flat_set.hpp>
#include <boost/unordered/unordered_flat_map.hpp>
#include <osg/Node>
#include <osg/Vec2i>
#include <osg/Vec3f>

#include <components/esm/refid.hpp>
#include <components/rtx/containers/scratch.hpp>
#include <components/rtx/containers/slots.hpp>
#include <components/rtx/mirror/templates/contentsource.hpp>
#include <components/rtx/mirror/templates/preparedmodel.hpp>
#include <components/rtx/mirror/templates/templatewalk.hpp>
#include <components/rtx/scene/refusal.hpp>
#include <components/terrain/objectstorage.hpp>
#include <components/terrain/pagedcellref.hpp>
#include <components/terrain/storage.hpp>
#include <components/vfs/pathutil.hpp>

#include "cellworld.hpp"
#include "groundreader.hpp"
#include "preparedcell.hpp"
#include "preparedgrass.hpp"
#include "readermemory.hpp"

namespace Rtx
{
    class ContentSource;
    class GroundcoverSource;

    /// What a reader has out: the cells and the groundcover it lent, and the holds on its models, one a cell or a
    /// groundcover that names one.
    struct ReaderLent
    {
        std::size_t mCells = 0;
        std::size_t mGrass = 0;
        std::size_t mModelHolds = 0;
    };

    /// Reads one cell (its ground and its paged references) into a `PreparedCell`, on whichever thread owns this: what
    /// `Terrain::ObjectPaging::createChunk` reads through `Terrain::ObjectStorage`, and none of what it merges. A model
    /// is read once and lent to every cell that names it, and so is an image; a lend is a cell's and not the frame's,
    /// because the frame cannot know what this has lent since it last looked, and `CellHolds` counts what the frame
    /// holds beside it. One instance a thread.
    class CellReader
    {
    public:
        /// Reads what `world` names, which is readable (`CellWorld::isReadable`): the walk of a
        /// template descends into what its mask lets the frame walk reach, so the two reach the
        /// same drawables, and every reference stands under its `mAbove`.
        explicit CellReader(const CellWorld& world);

        /// Reads the cell at `cell`: its ground, the lights of its `LIGH` references, and, where the world reads its
        /// statics, every reference that names a model with something to trace, as one `PreparedRef` each. The cell is
        /// lent, and `giveBack` is where it returns; every model and ground texture it names is lent to it as well, one
        /// hold each, and those come back on their own.
        ///
        /// A stop asked between two references ends the read there, for a reader about to go with everything it lent.
        PreparedCell& read(const osg::Vec2i& cell, const std::stop_token& stop);

        /// Takes a cell back, once the frame has copied what it wanted of it.
        void giveBack(PreparedCell& cell);

        /// Reads the groundcover of the cell at `cell`: a `PreparedRef` a plant, of a model read as
        /// groundcover (`readModel`). Lent as a cell is, its models lent to it a hold each; nothing
        /// for a world with no groundcover. `giveBack` is where it returns.
        PreparedGrass& readGrass(const osg::Vec2i& cell, const std::stop_token& stop);

        /// Takes a cell's groundcover back, once the frame has copied what it wanted of it.
        void giveBack(PreparedGrass& grass);

        /// Takes back one cell's hold on a model. The model goes where it was the last, and its
        /// images with it where nothing else names them.
        void giveBack(PreparedModel& model);

        /// What the models this made keep, lent and spare. Walks every one, so it is asked once a
        /// cell read, on the reader's own thread.
        ReaderMemory measure() const;

        /// What is out now, each of which comes back once.
        ReaderLent getLent() const;

    private:
        /// Reads the cell into `prepared`, which `read` has taken and lends after: the whole of a
        /// read but the pool's part.
        void fill(PreparedCell& prepared, const osg::Vec2i& cell, const std::stop_token& stop);

        /// What a lamp's model says of its light: where the light stands in its reference's own space, the origin
        /// for a lamp with no model; whether the model holds nothing drawn (`PreparedLight::mBodiless`), as none
        /// does; and how wide what glows in it is (`SceneUtil::glowRadiusOf`), in the reference's own space.
        struct LampModel
        {
            osg::Vec3f mAnchor;
            bool mBodiless = true;
            std::optional<float> mGlowRadius;
        };

        /// What `readLamp` carried of a reference.
        struct CarriedLamp
        {
            /// Its record is a lamp's that casts, so its light is carried: a lamp is its own light's
            /// brightest surface, and a point of light long after it is a pixel.
            bool mCarried = false;

            /// And that lamp gives light (`givesLight`), so its model is a lamp body.
            bool mGivesLight = false;
        };

        /// Carries the light of `ref` where its record is a lamp's that casts, and says what it
        /// carried.
        CarriedLamp readLamp(const Terrain::PagedCellRef& ref, PreparedCell& prepared);

        /// Appends `ref` as a `PreparedRef` where it names a model with something to trace, out of
        /// the size rule's reach where a lamp is carried or the model emits.
        void readStatic(const Terrain::PagedCellRef& ref, CarriedLamp lamp, PreparedCell& prepared);

        /// The model path `record` names, as `readModel` files it — empty where it names none.
        const VFS::Path::Normalized& modelPathOf(const ESM::RefId& record);

        /// What a lamp record's model says of its light, and a model that does not read as none.
        const LampModel& lampModelOf(const ESM::RefId& lamp);

        /// The model at `path`, read whole where this holds none under that path. Null where nothing stands for the
        /// path. Refused, with no part and `PreparedModel::mRefused` saying why, where the template describes a mesh
        /// this renderer cannot take.
        ///
        /// **Read as groundcover where `use` says**, and filed apart from the same file read as a static:
        /// upstream's groundcover states an alpha test of 128 / 255 with no blend over every model it draws, because
        /// MGE's content states no alpha it can be trusted with (`MWRender::Groundcover`). Each such reading says so
        /// (`MaterialReading::mGroundcover`), and the frame keys it apart from a static's material.
        PreparedModel* readModel(VFS::Path::NormalizedView path, ModelUse use);

        /// `readModel` for a reference: null where it stands nothing, no model or one with no part,
        /// and the model's refusal added to `refusals` where it has one.
        PreparedModel* readStanding(VFS::Path::NormalizedView path, ModelUse use, std::vector<Refusal>& refusals);

        /// Appends a reference of `model` to `models` and `refs`, the model lent once to the list
        /// however many of its references stand: what a cell's statics and its grass both keep.
        void addReference(PreparedModel& model, const PreparedRef& ref, std::vector<PreparedModel*>& models,
            std::vector<PreparedRef>& refs);

        /// The image at `path` as the content answers it, or null where none reads there: a file that does not read
        /// keeps its layer and its path, for the texture table to stand in and refuse.
        osg::ref_ptr<const osg::Image> openImage(const VFS::Path::Normalized& path);

        const Terrain::ObjectStorage& mStorage;
        ContentSource& mContent;
        ESM::RefId mWorldspace;
        osg::Node::NodeMask mMask;
        GroundcoverSource* mGroundcover;
        bool mStatics;

        GroundReader mGround;

        /// What this thread computes from the content, its every read reaching the store's files.
        ThreadContent mComputed;
        TemplateWalk mWalk;

        /// What the storage and the groundcover read this reader's cells with, each kept from one cell to the next;
        /// the groundcover's is null where the world has none.
        std::unique_ptr<Terrain::RefCollector> mCollector;
        std::unique_ptr<Terrain::RefCollector> mGrassCollector;

        // Refilled per cell, per model and per image.
        std::vector<Terrain::PagedCellRef> mRefScratch;

        Spares<PreparedCell> mCells;
        Spares<PreparedGrass> mGrass;
        Spares<PreparedModel> mModels;

        /// What a model is filed under: its path, and whether it was read as groundcover.
        using ModelKey = std::pair<std::string_view, ModelUse>;

        /// What the table is ordered by: the path each model is filed under.
        struct PathOf
        {
            ModelKey operator()(const PreparedModel* held) const { return { held->mPath, held->mUse }; }
        };

        /// Every model lent, sorted by path — searched rather than keyed, because a lookup then costs no node and
        /// no string.
        boost::container::flat_set<PreparedModel*, KeyedLess<ModelKey, PathOf>, std::vector<PreparedModel*>>
            mModelsByPath;

        /// The model path each record names, as `readModel` files it — empty where the record
        /// names none. Built the first time a reference to the record is met and kept for the
        /// reader's life, because a record's model does not change and building the path is two
        /// strings, which every static reference of every cell read would otherwise pay. Hashed and not sorted, as
        /// `CellHolds` is: a sorted vector shifted its paths at each of the thousands of records a session meets.
        boost::unordered_flat_map<ESM::RefId, VFS::Path::Normalized, std::hash<ESM::RefId>> mModelPaths;

        /// What each lamp record's model says of its light, found the first time a reference to it is met
        /// and kept for the same reason: apart from the model's reading, because the light is
        /// carried whether or not the statics are read.
        boost::unordered_flat_map<ESM::RefId, LampModel, std::hash<ESM::RefId>> mLampModels;
    };
}
