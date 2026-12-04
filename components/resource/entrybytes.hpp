#pragma once

#include <cstdint>

#include <osg/CopyOp>
#include <osg/Object>

namespace osg
{
    class Node;
}

namespace Nif
{
    struct NIFFile;
}

namespace SceneUtil
{
    struct KeyframeHolder;
}

/// **What an entry of each resource cache takes of the heap**, which its cache states to the budget
/// (`Resource::Loaded`): the data by its own arithmetic, and the objects that hold it by the blocks the allocator
/// gave them (`Platform::blockBytes`), since a NIF record's or a scene node's type is not the loader's to know. A
/// cache that states less holds more than its budget: the keyframes stated a `.kf` file's bytes for keys 4.5 times
/// as large in memory (`docs/research/2026-12-04-repack-heap-by-owner.md`).
namespace Resource
{
    struct BulletShape;

    /// A scene template's bytes: its geometry's data, and the blocks of the objects that hold it.
    struct TemplateBytes
    {
        /// Every array and index list of each drawable, skinned and morphed ones by their source and their targets,
        /// a skinned one's bones and influences, and what a deriver kept beside a geometry (`DerivedBytes`). Not the
        /// two copies of its source's vertices, normals and tangents a skinned one makes to write its pose into,
        /// which it lets nobody read: a twelfth of the Repack's templates.
        std::uint64_t mGeometry = 0;

        /// The nodes and drawables themselves, their arrays' and primitive sets' objects and buffer objects, their
        /// callbacks and what their user data holds. Not their state sets, which templates share
        /// (`SharedStateManager`), nor their images, which the image cache counts once however many templates share
        /// one, nor the lists a drawable and a buffer object keep a graphics context each, which OpenSceneGraph
        /// sizes.
        std::uint64_t mObjects = 0;

        std::uint64_t total() const { return mGeometry + mObjects; }
    };

    TemplateBytes templateBytes(osg::Node& node);

    /// What a deriver keeps among a geometry's user objects (`ModelDeriver`), counted in its template's geometry.
    class DerivedBytes : public osg::Object
    {
    public:
        virtual std::uint64_t getBytes() const = 0;

    protected:
        DerivedBytes() = default;
        DerivedBytes(const DerivedBytes& copy, const osg::CopyOp& op)
            : osg::Object(copy, op)
        {
        }
        ~DerivedBytes() override = default;
    };

    /// The blocks of `file`'s records, which stand beside what they read: a record's arrays are the file's own bytes,
    /// near enough, and the record that holds them is not in the file.
    std::uint64_t recordBytes(const Nif::NIFFile& file);

    /// What `holder`, read from the `.kf` file `file`, keeps once the file is let go: each key list of the file's
    /// keyframe data that a controller shares, at its capacity, and the controllers' own blocks. A key holds a
    /// value and two tangents whatever its interpolation, a rotation's of doubles: 104 bytes for the file's 20. Not
    /// its text keys, under a hundredth of the keys. Asked before anything but the holder shares the file's lists.
    std::uint64_t keyframeBytes(const Nif::NIFFile& file, const SceneUtil::KeyframeHolder& holder);

    /// What `shape` holds: each part's shape objects, its triangles' vertices and indices, and the tree Bullet built
    /// over them, by Bullet's own count of it (`btQuantizedBvh::calculateSerializeBufferSize`).
    std::uint64_t shapeBytes(BulletShape& shape);
}
