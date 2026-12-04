#pragma once

#include <cstdint>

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
/// (`Resource::Loaded`): the data by its own arithmetic, the objects that hold it by the blocks the allocator
/// gave them (`Platform::blockBytes`), since a NIF record's or a scene node's type is not the loader's to know, and
/// what an object holds that only its type knows by asking it (`Resource::HeldBytes`). A tree is a node a value, by
/// what its library asks for one (`Resource::treeNodeBytes`). A cache that states less holds more than its budget:
/// the keyframes stated a `.kf` file's bytes for keys 4.5 times as large in memory
/// (`docs/research/2026-12-04-repack-heap-by-owner.md`).
///
/// **Not counted: what `std::make_shared` made**, an object in one block with the library's counts ahead of it,
/// which neither the object's type nor the allocator states from a pointer to the object: a controller's function
/// and source (`SceneUtil::Controller`), a keyframe controller's time (`SceneUtil::KeyframeController::mTime`), and
/// of a key list its counts alone, the list itself being stated by its size. The first two came to 0.16 MiB of the
/// 550 the caches held at the Repack's first stop (the same note). Refused: the library's block modelled, as
/// Chromium's estimator models libc++'s, a guess where every other figure here is asked of what made it.
namespace Resource
{
    class Animation;
    struct BulletShape;

    /// A scene template's bytes: its geometry's data, and the blocks of the objects that hold it.
    struct TemplateBytes
    {
        /// Every array and index list of each drawable, skinned and morphed ones by their source and their targets,
        /// a skinned one's bones and influences, and a particle system's particles. A skinned or morphed drawable
        /// holds no copy to pose into until a cull first poses it, and nothing culls a template.
        std::uint64_t mGeometry = 0;

        /// What its nodes, drawables, callbacks, user objects and particle operators state they hold past their
        /// blocks (`HeldBytes`): a controller its key lists, an emitter its placer, shooter and counter, a deriver
        /// what it kept beside a geometry. A model's text keys, which ride its root as a plain value. An animation
        /// manager's animations (a COLLADA model's, through osgAnimation) stand here with their keyframes, which the
        /// model's keyframe entry shares and leaves to the template.
        std::uint64_t mHeld = 0;

        /// The nodes and drawables themselves, their arrays' and primitive sets' objects and buffer objects, their
        /// callbacks, particle operators, the curves of a system's particles and of an emitter's own, and what their
        /// user data holds, each with its name past what a string holds in itself. Not their state sets, which
        /// templates share (`SharedStateManager`), nor their images, which the image cache counts once however
        /// many templates share one, nor the lists a drawable, a buffer object and a texture keep a graphics context
        /// each, which OpenSceneGraph sizes, nor the lists a node keeps of its parents, a group of its children and
        /// a geometry of its primitive sets, under a hundredth of a template (`docs/architecture.md`).
        std::uint64_t mObjects = 0;

        std::uint64_t total() const { return mGeometry + mHeld + mObjects; }
    };

    TemplateBytes templateBytes(osg::Node& node);

    /// What `track` takes with its own block: its channels, each with its sampler and target. Not their keyframes,
    /// which a track shares with the animation its channels were cloned from.
    std::uint64_t trackBytes(const Animation& track);

    /// The blocks of `file`'s records, which stand beside what they read: a record's arrays are the file's own bytes,
    /// near enough, and the record that holds them is not in the file.
    std::uint64_t recordBytes(const Nif::NIFFile& file);

    /// What `holder` keeps: its controllers' blocks and what each states it holds (`HeldBytes`), a `.kf` file's its
    /// key lists at their capacity, the map that names them, a node and a name a controller, and its text keys, a
    /// node and a text a key and a group. A key holds a value and two tangents whatever its interpolation, a
    /// rotation's of doubles: 104 bytes for the file's 20.
    std::uint64_t keyframeBytes(const SceneUtil::KeyframeHolder& holder);

    /// What `shape` holds: each part's shape objects, its triangles' vertices and indices, and the tree Bullet built
    /// over them, by Bullet's own count of it (`btQuantizedBvh::calculateSerializeBufferSize`).
    std::uint64_t shapeBytes(BulletShape& shape);
}
